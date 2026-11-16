#include "AppRegistry.hpp"
#include "RegistryStorage.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>

#include "esp_partition.h"
#include "nvs.h"

namespace {
struct AppSummary {
  char id[64]{}, text[128]{};
};
#if XIAOKE_CARD_ARTWORK
constexpr char kIconNamespace[] = "xk_card_icons";
struct CachedAppIcon {
  char id[64]{}, version[32]{};
  CardIcon art;
};
#endif
constexpr char kNamespace[] = "xiaoke_apps";
// All current compact records share this NVS key.
constexpr char kKey[] = "registry_v2";

bool terminated(const char *value, size_t capacity) {
  return value && memchr(value, 0, capacity) != nullptr;
}

bool dynamic_label(const char *label, size_t capacity) {
  if (!terminated(label, capacity) || !label[0])
    return false;
  for (const char *fixed : {"nvs", "otadata", "phy_init", "factory"})
    if (!strcmp(label, fixed))
      return false;
  return true;
}

bool valid_registry(const AppRegistry &registry) {
  if (registry.version != XIAOKE_APP_REGISTRY_VERSION ||
      registry.count > XIAOKE_MAX_INSTALLED_APPS)
    return false;
  // Recovery geometry is a runtime fact across exact board profiles.
  // Installed data can never move a protected factory boundary.
  const auto *factory = esp_partition_find_first(
      ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
  if (!factory || factory->address != 0x20000 || factory->size < 0x100000 ||
      (factory->size & 0xffff) || factory->size > UINT32_MAX - factory->address)
    return false;
  const uint32_t pool_begin = factory->address + factory->size;
  for (size_t i = 0; i < registry.count; ++i) {
    const auto &app = registry.apps[i];
    if (!app.valid || !terminated(app.id, sizeof(app.id)) || !app.id[0] ||
        !terminated(app.version, sizeof(app.version)) ||
        !terminated(app.name, sizeof(app.name)) ||
        !dynamic_label(app.label, sizeof(app.label)) ||
        app.subtype < ESP_PARTITION_SUBTYPE_APP_OTA_MIN ||
        app.subtype >= ESP_PARTITION_SUBTYPE_APP_OTA_MAX ||
        app.address < pool_begin || (app.address & 0xffff) || !app.size ||
        (app.size & 0xfff) || app.size > UINT32_MAX - app.address ||
        app.data_count > MANIFEST_MAX_INSTALL_PARTITIONS)
      return false;
    for (size_t j = 0; j < app.data_count; ++j) {
      if (!dynamic_label(app.data_labels[j], sizeof(app.data_labels[j])) ||
          !strcmp(app.data_labels[j], app.label))
        return false;
      for (size_t k = 0; k < j; ++k)
        if (!strcmp(app.data_labels[j], app.data_labels[k]))
          return false;
    }
    for (size_t j = 0; j < i; ++j) {
      const auto &other = registry.apps[j];
      if (!strcmp(app.id, other.id) || !strcmp(app.label, other.label))
        return false;
      for (size_t k = 0; k < other.data_count; ++k) {
        if (!strcmp(app.label, other.data_labels[k]))
          return false;
        for (size_t n = 0; n < app.data_count; ++n)
          if (!strcmp(app.data_labels[n], other.data_labels[k]))
            return false;
      }
      for (size_t k = 0; k < app.data_count; ++k)
        if (!strcmp(app.data_labels[k], other.label))
          return false;
    }
  }
  return true;
}
} // namespace

bool app_registry_load(AppRegistry *registry) {
  if (!registry)
    return false;
  *registry = AppRegistry{};
  nvs_handle_t handle = 0;
  const esp_err_t opened = nvs_open(kNamespace, NVS_READONLY, &handle);
  if (opened == ESP_ERR_NVS_NOT_FOUND)
    return true;
  if (opened != ESP_OK)
    return false;
  std::unique_ptr<uint8_t[]> encoded(new (std::nothrow) uint8_t[sizeof(*registry)]);
  if (!encoded) {
    nvs_close(handle);
    return false;
  }
  size_t size = sizeof(*registry);
  esp_err_t err = nvs_get_blob(handle, kKey, encoded.get(), &size);
  nvs_close(handle);
  if (err == ESP_ERR_NVS_NOT_FOUND) {
    *registry = AppRegistry{};
    return true;
  }
  if (err != ESP_OK || size > sizeof(*registry) ||
      !registry_storage::decode(encoded.get(), size, *registry) || !valid_registry(*registry)) {
    printf("[app_registry] load error=%d bytes=%u count=%u version=%u\n",
           int(err), unsigned(size), unsigned(registry->count),
           unsigned(registry->version));
    *registry = AppRegistry{};
    return false;
  }
  // label 是持久身份，OTA subtype 在删除/安装后可被连续重排。
  // 使用重启后 IDF 加载的表刷新编号，不把旧编号当成当前启动事实。
  for (size_t i = 0; i < registry->count; ++i) {
    auto &app = registry->apps[i];
    const auto *partition = esp_partition_find_first(
        ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, app.label);
    if (partition && partition->subtype >= ESP_PARTITION_SUBTYPE_APP_OTA_MIN &&
        partition->subtype < ESP_PARTITION_SUBTYPE_APP_OTA_MAX) {
      app.subtype = partition->subtype;
      // 保留登记时的地址/容量作为一致性凭据；不能用当前表悄悄覆盖，
      // 否则错误的 label 指向会被包装成合法旧 App，更新时可能擦错槽。
    }
  }
  return true;
}

bool app_registry_save(const AppRegistry &registry) {
  if (!valid_registry(registry)) {
    printf("[app_registry] invalid record count=%u\n",
           unsigned(registry.count));
    return false;
  }
  std::unique_ptr<uint8_t[]> encoded(new (std::nothrow) uint8_t[sizeof(registry)]);
  if (!encoded) return false;
  const size_t bytes = registry_storage::encode(registry, encoded.get(), sizeof(registry));
  if (!bytes) return false;
  nvs_handle_t handle = 0;
  if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK)
    return false;
  esp_err_t err = nvs_set_blob(handle, kKey, encoded.get(), bytes);
  if (err == ESP_OK)
    err = nvs_commit(handle);
  nvs_close(handle);
  if (err != ESP_OK) {
    printf("[app_registry] persist error=%d bytes=%u\n", int(err),
           unsigned(bytes));
  }
  return err == ESP_OK;
}

const InstalledAppRecord *app_registry_find(const AppRegistry &registry,
                                            const char *app_id) {
  if (!app_id || !app_id[0])
    return nullptr;
  for (size_t i = 0; i < registry.count; ++i) {
    if (registry.apps[i].valid &&
        strncmp(registry.apps[i].id, app_id, sizeof(registry.apps[i].id)) == 0)
      return &registry.apps[i];
  }
  return nullptr;
}

bool app_registry_remove(const char *app_id) {
  AppRegistry registry;
  if (!app_registry_load(&registry))
    return false;
  for (size_t i = 0; i < registry.count; ++i) {
    if (registry.apps[i].valid && app_id &&
        strcmp(registry.apps[i].id, app_id) == 0) {
#if XIAOKE_CARD_ARTWORK
      const auto removed = registry.apps[i];
#endif
      for (size_t j = i + 1; j < registry.count; ++j)
        registry.apps[j - 1] = registry.apps[j];
      registry.apps[registry.count - 1] = InstalledAppRecord{};
      --registry.count;
      if (!app_registry_save(registry)) return false;
#if XIAOKE_CARD_ARTWORK
      CardIcon missing;
      missing.state = CardIcon::Missing;
      app_registry_save_icon(removed, missing);
#endif
      return true;
    }
  }
  return true;
}

bool app_registry_upsert(const ManifestApp &manifest, const char *label,
                         uint8_t subtype, uint32_t address, uint32_t size,
                         const char *const *data_labels, size_t data_count,
                         const uint8_t *install_id) {
  if (!manifest.id[0] || !label || !label[0] ||
      data_count > MANIFEST_MAX_INSTALL_PARTITIONS)
    return false;
  AppRegistry registry;
  if (!app_registry_load(&registry))
    return false;
  InstalledAppRecord *record = nullptr;
  for (size_t i = 0; i < registry.count; ++i) {
    if (registry.apps[i].valid &&
        strcmp(registry.apps[i].id, manifest.id) == 0) {
      record = &registry.apps[i];
      break;
    }
  }
  if (!record) {
    if (registry.count >= XIAOKE_MAX_INSTALLED_APPS)
      return false;
    record = &registry.apps[registry.count++];
  }
  *record = InstalledAppRecord{};
  record->valid = 1;
  record->subtype = subtype;
  record->address = address;
  record->size = size;
  strncpy(record->id, manifest.id, sizeof(record->id) - 1);
  strncpy(record->version, manifest.version, sizeof(record->version) - 1);
  strncpy(record->name, manifest.name, sizeof(record->name) - 1);
  strncpy(record->label, label, sizeof(record->label) - 1);
  record->data_count = static_cast<uint8_t>(data_count);
  if (install_id)
    memcpy(record->install_id, install_id, sizeof(record->install_id));
  for (size_t i = 0; i < data_count; ++i) {
    if (!data_labels || !data_labels[i] || !data_labels[i][0])
      return false;
    strncpy(record->data_labels[i], data_labels[i],
            sizeof(record->data_labels[i]) - 1);
  }
  if (!app_registry_save(registry))
    return false;
  (void)app_registry_save_summary(*record, manifest.description);
  return true;
}

bool app_registry_save_summary(const InstalledAppRecord &app,
                               const char *description) {
  if (!app.valid || !app.id[0] ||
      !dynamic_label(app.label, sizeof(app.label)) || !description)
    return false;
  AppSummary value;
  snprintf(value.id, sizeof(value.id), "%s", app.id);
  snprintf(value.text, sizeof(value.text), "%s", description);
  // UTF-8 truncation must never leave half a character in the installed
  // preview.
  size_t n = strlen(value.text), start = n;
  while (start &&
         (static_cast<unsigned char>(value.text[start - 1]) & 0xc0) == 0x80)
    --start;
  if (start) {
    const unsigned char lead = value.text[start - 1];
    const size_t expected = lead < 0x80             ? 1
                            : (lead & 0xe0) == 0xc0 ? 2
                            : (lead & 0xf0) == 0xe0 ? 3
                            : (lead & 0xf8) == 0xf0 ? 4
                                                    : 1;
    if (n - (start - 1) < expected)
      value.text[start - 1] = 0;
  }
  nvs_handle_t handle;
  if (nvs_open("xk_app_info", NVS_READWRITE, &handle) != ESP_OK)
    return false;
  AppSummary current;
  size_t length = sizeof(current);
  if (nvs_get_blob(handle, app.label, &current, &length) == ESP_OK &&
      length == sizeof(current) && !memcmp(&current, &value, sizeof(value))) {
    nvs_close(handle);
    return true;
  }
  bool ok = nvs_set_blob(handle, app.label, &value, sizeof(value)) == ESP_OK &&
            nvs_commit(handle) == ESP_OK;
  nvs_close(handle);
  return ok;
}

bool app_registry_summary(const InstalledAppRecord &app, char *out,
                          size_t capacity) {
  if (!out || !capacity)
    return false;
  *out = 0;
  nvs_handle_t handle;
  if (nvs_open("xk_app_info", NVS_READONLY, &handle) != ESP_OK)
    return false;
  AppSummary value;
  size_t size = sizeof(value);
  auto err = nvs_get_blob(handle, app.label, &value, &size);
  nvs_close(handle);
  if (err != ESP_OK || size != sizeof(value) ||
      !memchr(value.id, 0, sizeof(value.id)) || strcmp(value.id, app.id) ||
      !memchr(value.text, 0, sizeof(value.text)))
    return false;
  snprintf(out, capacity, "%s", value.text);
  return true;
}

#if XIAOKE_CARD_ARTWORK
void app_registry_icon(const InstalledAppRecord &app, CardIcon &out) {
  out = {};
  nvs_handle_t handle;
  if (nvs_open(kIconNamespace, NVS_READONLY, &handle) != ESP_OK) return;
  CachedAppIcon cache;
  size_t size = sizeof(cache);
  const auto err = nvs_get_blob(handle, app.label, &cache, &size);
  nvs_close(handle);
  if (err == ESP_OK && size == sizeof(cache) && cache.art.state == CardIcon::Available &&
      !strncmp(cache.id, app.id, sizeof(cache.id)) &&
      !strncmp(cache.version, app.version, sizeof(cache.version)))
    out = cache.art;
}

void app_registry_save_icon(const InstalledAppRecord &app, const CardIcon &icon) {
  if (icon.state == CardIcon::Unspecified || !app.valid) return;
  CardIcon previous;
  app_registry_icon(app, previous);
  if (icon.state == CardIcon::Available && previous.state == CardIcon::Available &&
      !memcmp(icon.data, previous.data, sizeof(icon.data))) return;
  nvs_handle_t handle;
  if (nvs_open(kIconNamespace, NVS_READWRITE, &handle) != ESP_OK) return;
  esp_err_t err;
  if (icon.state == CardIcon::Available) {
    CachedAppIcon cache;
    snprintf(cache.id, sizeof(cache.id), "%s", app.id);
    snprintf(cache.version, sizeof(cache.version), "%s", app.version);
    cache.art = icon;
    err = nvs_set_blob(handle, app.label, &cache, sizeof(cache));
  } else {
    err = nvs_erase_key(handle, app.label);
  }
  if (err == ESP_OK) (void)nvs_commit(handle);
  nvs_close(handle);
}
#endif

bool app_registry_last_label(char *out, size_t capacity) {
  if (!out || capacity < 16)
    return false;
  *out = 0;
  nvs_handle_t handle;
  if (nvs_open("xiaoke_ui", NVS_READONLY, &handle) != ESP_OK)
    return false;
  size_t size = capacity;
  auto err = nvs_get_blob(handle, "last_app", out, &size);
  nvs_close(handle);
  if (err != ESP_OK || size < 2 || size > capacity || !memchr(out, 0, size)) {
    *out = 0;
    return false;
  }
  return true;
}
