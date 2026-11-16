#include "CoreUpdate.hpp"
#include "PartitionTableRead.hpp"
#include "esp_app_desc.h"
#include "esp_image_format.h"
#include "esp_ota_ops.h"
#include "nvs.h"
#include "psa/crypto.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <strings.h>

namespace {
constexpr char kNamespace[] = "xiaoke_core";
constexpr char kKey[] = "update_v1";
enum class ReadResult { Absent, Present, Failed };

bool text(const char *s, size_t size) {
  return s && s[0] && memchr(s, 0, size);
}

bool valid(const CoreUpdateRecord &r) {
  if (r.version != 1 || !text(r.label, sizeof(r.label)) ||
      !text(r.release, sizeof(r.release)) ||
      !text(r.sha256, sizeof(r.sha256)) || strlen(r.sha256) != 64 ||
      !strcmp(r.label, "factory") || !r.image_size ||
      r.image_size > r.partition_size || r.address < 0x120000 ||
      (r.address & 0xffff) || (r.partition_size & 0xfff) ||
      r.partition_size > UINT32_MAX - r.address)
    return false;
  for (unsigned i = 0; i < 64; ++i)
    if (!((r.sha256[i] >= '0' && r.sha256[i] <= '9') ||
          (r.sha256[i] >= 'a' && r.sha256[i] <= 'f') ||
          (r.sha256[i] >= 'A' && r.sha256[i] <= 'F')))
      return false;
  return true;
}

ReadResult read_record(CoreUpdateRecord *record) {
  nvs_handle_t handle = 0;
  esp_err_t error = nvs_open(kNamespace, NVS_READONLY, &handle);
  if (error == ESP_ERR_NVS_NOT_FOUND)
    return ReadResult::Absent;
  if (error != ESP_OK)
    return ReadResult::Failed;
  size_t size = sizeof(*record);
  error = nvs_get_blob(handle, kKey, record, &size);
  nvs_close(handle);
  if (error == ESP_ERR_NVS_NOT_FOUND)
    return ReadResult::Absent;
  return error == ESP_OK && size == sizeof(*record) && valid(*record)
             ? ReadResult::Present
             : ReadResult::Failed;
}

bool save(const CoreUpdateRecord &record) {
  if (!valid(record))
    return false;
  nvs_handle_t handle = 0;
  if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK)
    return false;
  esp_err_t error = nvs_set_blob(handle, kKey, &record, sizeof(record));
  if (error == ESP_OK)
    error = nvs_commit(handle);
  nvs_close(handle);
  return error == ESP_OK;
}

bool digest(const esp_partition_t *partition, uint32_t size, char output[65]) {
  if (!partition || !size || size > partition->size)
    return false;
  psa_hash_operation_t hash = PSA_HASH_OPERATION_INIT;
  if (psa_hash_setup(&hash, PSA_ALG_SHA_256) != PSA_SUCCESS)
    return false;
  std::array<uint8_t, 1024> buffer{};
  bool ok = true;
  for (uint32_t offset = 0; ok && offset < size;) {
    const size_t count = std::min<size_t>(buffer.size(), size - offset);
    ok =
        esp_partition_read(partition, offset, buffer.data(), count) == ESP_OK &&
        psa_hash_update(&hash, buffer.data(), count) == PSA_SUCCESS;
    offset += count;
  }
  uint8_t bytes[32] = {};
  size_t length = 0;
  ok = ok &&
       psa_hash_finish(&hash, bytes, sizeof(bytes), &length) == PSA_SUCCESS &&
       length == sizeof(bytes);
  (void)psa_hash_abort(&hash);
  if (!ok)
    return false;
  constexpr char hex[] = "0123456789abcdef";
  for (unsigned i = 0; i < sizeof(bytes); ++i) {
    output[2 * i] = hex[bytes[i] >> 4];
    output[2 * i + 1] = hex[bytes[i] & 15];
  }
  output[64] = 0;
  return true;
}

bool image(const esp_partition_t *partition, const CoreUpdateRecord &record) {
  esp_app_desc_t description{};
  esp_image_metadata_t metadata{};
  if (!partition || record.image_size > partition->size ||
      esp_ota_get_partition_description(partition, &description) != ESP_OK ||
      !text(description.project_name, sizeof(description.project_name)) ||
      !text(description.version, sizeof(description.version)) ||
      strcmp(description.project_name,
             esp_app_get_description()->project_name) ||
      strcmp(description.version, record.release))
    return false;
  const esp_partition_pos_t position{partition->address, partition->size};
  char actual[65] = {};
  return esp_image_verify(ESP_IMAGE_VERIFY, &position, &metadata) == ESP_OK &&
         metadata.image_len > 0 && metadata.image_len <= record.image_size &&
         digest(partition, record.image_size, actual) &&
         !strcasecmp(actual, record.sha256);
}

bool geometry(const esp_partition_t *factory, const esp_partition_t *staging,
              const CoreUpdateRecord &record) {
  return factory && staging && factory != staging &&
         factory->address == 0x20000 && factory->size >= 0x100000 &&
         !(factory->size & 0xffff) &&
         factory->size <= UINT32_MAX - factory->address &&
         staging->type == ESP_PARTITION_TYPE_APP &&
         staging->subtype >= ESP_PARTITION_SUBTYPE_APP_OTA_MIN &&
         staging->subtype < ESP_PARTITION_SUBTYPE_APP_OTA_MAX &&
         staging->address == record.address &&
         staging->size == record.partition_size &&
         staging->address >= factory->address + factory->size &&
         record.image_size <= factory->size;
}
} // namespace

bool core_update_active() {
  CoreUpdateRecord record;
  return read_record(&record) != ReadResult::Absent;
}

bool core_update_prepare(const ManifestApp &manifest,
                         const esp_partition_t *staging) {
  if (strcmp(manifest.id, "xiaoke-base") || manifest.install_partition_count ||
      !staging)
    return false;
  CoreUpdateRecord record;
  record.address = staging->address;
  record.partition_size = staging->size;
  record.image_size = manifest.app_image_size;
  if (!text(staging->label, sizeof(staging->label)) ||
      !text(manifest.version, sizeof(manifest.version)) ||
      !text(manifest.app_sha256, sizeof(manifest.app_sha256)))
    return false;
  memcpy(record.label, staging->label, sizeof(record.label));
  memcpy(record.release, manifest.version, sizeof(record.release));
  memcpy(record.sha256, manifest.app_sha256, sizeof(record.sha256));
  const auto *factory = esp_partition_find_first(
      ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
  return valid(record) && geometry(factory, staging, record) &&
         image(staging, record) && save(record);
}

CoreUpdateAction core_update_resume(CoreUpdateRecord *completed) {
  CoreUpdateRecord record;
  const auto status = read_record(&record);
  if (status == ReadResult::Failed)
    return CoreUpdateAction::Failed;
  const auto *running = esp_ota_get_running_partition();
  const auto *factory = esp_partition_find_first(
      ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
  if (!running || !factory)
    return CoreUpdateAction::Failed;
  if (status == ReadResult::Absent &&
      running->subtype == ESP_PARTITION_SUBTYPE_APP_FACTORY)
    return CoreUpdateAction::None;
  // Only a prepared, durable update record authorizes factory promotion.
  // An ordinary App registry entry cannot supply that authority.
  if (status == ReadResult::Absent || !partition_table::CurrentChecksummed() ||
      psa_crypto_init() != PSA_SUCCESS)
    return CoreUpdateAction::Failed;
  if (running->subtype == ESP_PARTITION_SUBTYPE_APP_FACTORY &&
      image(factory, record)) {
    if (completed)
      *completed = record;
    return CoreUpdateAction::Reclaim;
  }
  const auto *staging = esp_partition_find_first(
      ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, record.label);
  if (!geometry(factory, staging, record) || !image(staging, record))
    return CoreUpdateAction::Failed;
  if (running->subtype != ESP_PARTITION_SUBTYPE_APP_FACTORY &&
      (running->address != staging->address || running->size != staging->size))
    return CoreUpdateAction::Failed;
  // Persist the staging boot choice before factory is ever erased. Reset
  // during copying boots this untouched source and repeats the whole copy.
  if (esp_ota_set_boot_partition(staging) != ESP_OK)
    return CoreUpdateAction::Failed;
  if (running->subtype == ESP_PARTITION_SUBTYPE_APP_FACTORY)
    return CoreUpdateAction::Restart;
  const uint32_t copy_size = (record.image_size + 15u) & ~15u;
  if (copy_size < record.image_size || copy_size > staging->size ||
      copy_size > factory->size ||
      esp_partition_copy(factory, 0, staging, 0, copy_size) != ESP_OK ||
      !image(factory, record) || esp_ota_set_boot_partition(factory) != ESP_OK)
    return CoreUpdateAction::Failed;
  return CoreUpdateAction::Restart;
}

bool core_update_clear() {
  nvs_handle_t handle = 0;
  const esp_err_t opened = nvs_open(kNamespace, NVS_READWRITE, &handle);
  if (opened != ESP_OK)
    return false;
  esp_err_t error = nvs_erase_key(handle, kKey);
  if (error == ESP_ERR_NVS_NOT_FOUND)
    error = ESP_OK;
  if (error == ESP_OK)
    error = nvs_commit(handle);
  nvs_close(handle);
  return error == ESP_OK;
}
