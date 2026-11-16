#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#if defined(__cplusplus) && XIAOKE_CARD_ARTWORK
#include "card_icon.hpp"
#endif

/* Launcher 2.8 风格的合并镜像安装描述。 */
// The UI derives the page size from the current display capacity. Keep the
// parser bound above the old eight-item default so larger screens do not
// paginate early merely because the response buffer was too small.
#define MANIFEST_MAX_APPS 16
#define MANIFEST_MAX_INSTALL_PARTITIONS 4
#define MANIFEST_URL_LEN 512

typedef struct {
    char type[8];
    char subtype[16];
    char label[16];
    uint32_t source_offset;
    uint32_t copy_size;
    uint32_t partition_size;
    char sha256[65];
} ManifestInstallPartition;

typedef struct ManifestApp {
    char id[64];
    char name[64];
    char version[32];
    char board[96];
    char target[16];
    char layout_id[65];       /* 源分区表摘要；不作为目标动态表的固定约束 */
    char sha256[65];          /* 合并镜像整体摘要 */
    char bin_url[MANIFEST_URL_LEN];
    char category[24];
    char description[128];
    uint8_t featured;
    bool favorited;
    uint32_t min_flash_size;
    size_t size;
    uint32_t app_source_offset;
    uint32_t app_image_size;
    uint32_t app_partition_size;
    char app_sha256[65];
    int install_partition_count;
    ManifestInstallPartition install_partitions[MANIFEST_MAX_INSTALL_PARTITIONS];
} ManifestApp;

typedef struct {
    int version;
    char base_version[32];
    bool has_base;
    ManifestApp base;
    int count;
    uint32_t page;
    uint64_t epoch;
    uint32_t total;
    bool has_more;
    int category_count;
    char categories[MANIFEST_MAX_APPS][24];
    ManifestApp apps[MANIFEST_MAX_APPS];
#if defined(__cplusplus) && XIAOKE_CARD_ARTWORK
    CardIcon card_icons[MANIFEST_MAX_APPS];
#endif
} ManifestIndex;

#ifdef __cplusplus
inline constexpr char kLANInstallSource[] = "https://lan-install.invalid/";
extern "C" {
#endif
void manifest_clear(ManifestIndex *index);
bool manifest_parse(const char *json, size_t max_image_size, const char *board,
                    const char *target, const char *layout_id, ManifestIndex *out);
bool manifest_validate_artifact(const ManifestApp *app, size_t max_image_size, const char *board,
                                const char *target, const char *layout_id);
bool manifest_parse_local_app(const char *json, size_t max_image_size, const char *board,
                              const char *target, const char *layout_id, ManifestApp *out);
#ifdef __cplusplus
}
#endif
