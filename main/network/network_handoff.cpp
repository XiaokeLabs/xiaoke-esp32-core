#include "network_handoff.h"

#include <cstring>
#include "nvs.h"

namespace {
constexpr char kNamespace[] = "xiaoke_net";
constexpr uint8_t kSchema = 1;
}

extern "C" bool network_handoff_publish(const char *transport, const char *ssid,
                                          const char *password, const char *apn)
{
    if (!transport || !transport[0] || std::strlen(transport) >= 16 ||
        (ssid && std::strlen(ssid) >= 33) || (password && std::strlen(password) >= 65) ||
        (apn && std::strlen(apn) >= 64)) return false;
    nvs_handle_t handle = 0;
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK) return false;
    esp_err_t err = nvs_set_u8(handle, "schema", kSchema);
    if (err == ESP_OK) err = nvs_set_str(handle, "transport", transport);
    if (err == ESP_OK) err = nvs_set_str(handle, "ssid", ssid ? ssid : "");
    if (err == ESP_OK) err = nvs_set_str(handle, "pass", password ? password : "");
    if (err == ESP_OK) err = nvs_set_str(handle, "apn", apn ? apn : "");
    if (err == ESP_OK) err = nvs_set_u8(handle, "ready", 1);
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err == ESP_OK;
}

extern "C" bool network_handoff_clear(void)
{
    nvs_handle_t handle = 0;
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK) return false;
    (void)nvs_erase_all(handle);
    const esp_err_t err = nvs_commit(handle);
    nvs_close(handle);
    return err == ESP_OK;
}
