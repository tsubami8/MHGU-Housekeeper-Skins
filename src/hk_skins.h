#ifndef HK_SKINS_H
#define HK_SKINS_H

#include "hk_bridge.h"

#define HK_MAX_SKINS     256u
#define HK_MAX_FILES     1536u
#define HK_MAX_HANDLES   64u
#define HK_SKIN_MAGIC    0x484b0000u  // "HK\0\0"
#define HK_SKIN_FILE_TAG 0x684b0000u  // disjoint file handle tag for GOT FS callbacks

#define HK_ARC_MOD 0x58a15856u
#define HK_ARC_CTC 0x535d969fu
#define HK_ARC_CCL 0x0026e7ffu
#define HK_ARC_XFS 0x66c89ed2u

#define HK_OFF_SRESOURCE_PTR   0x2126a64u
#define HK_OFF_MT_STR_FMT      0x7c8ce0u
#define HK_OFF_UNIT_SET_MODEL  0x3071f8u
#define HK_OFF_UNIT_SET_CHAIN  0x307238u
#define HK_OFF_UNIT_SET_COL    0x307278u
#define HK_OFF_RES_RELEASE     0x887660u
#define HK_PLAYER_HAIR_EXTRA   0x23a8u

typedef struct {
    wchar_t full_path[560];
    u32 mod_hash;
    u64 file_size;
    u16 skin_idx;
    u8 slot; // 0=body, 1=arm, 2=wst, 3=leg, 4=helm
    u8 logged_path;
    u8 logged_mod;
} HkSkinArc;

typedef struct {
    char key[256];          // "builtin:Manuka" or "wardrobe:<rel>:<sex>:<sub3>"
    char display_name[128]; // UTF-8 display name in menu
    u8 gender;              // 0 = male, 1 = female
    u8 parts_mask;          // bit i set if part i exists
    u8 is_builtin;
    u16 part_file[5];       // 1-based index into g_hk_files
} HkSkinEntry;

typedef struct {
    FILE *fp;
    u64 size;
    u64 pos;
    int in_use;
} HkOpenFile;

static HkSkinEntry g_hk_skins[HK_MAX_SKINS];
static u32 g_hk_skin_count = 0;
static HkSkinArc g_hk_files[HK_MAX_FILES + 1u]; // 1-based
static u32 g_hk_file_count = 0;

static u32 g_hk_preview_ptr = 0; // kept in sync by hk_housekeeper.h
static u16 g_hk_bind_file[5];
static u16 g_hk_active_file = 0;
static u32 g_hk_active_slot = 0;
static u32 g_hk_res_seq = 0;

static HkOpenFile g_hk_handles[HK_MAX_HANDLES];
static CRITICAL_SECTION g_hk_cs;
static bool g_hk_cs_init = false;
static bool g_hk_fs_ready = false;
static bool g_hk_hle_ready = false;
static bool g_hk_late_done = false;
static bool g_hk_scanned = false;

static HkHleRegisterFn g_hk_hle_register = NULL;
static HkGuestCallFn g_hk_guest_call = NULL;
static HkFnHookGetFn g_hk_fnhook_get = NULL;
static HkFnHookSetFn g_hk_fnhook_set = NULL;
static HkFnHookCallOrigFn g_hk_fnhook_call_orig = NULL;

// nn::fs::OpenFile, ReadFile, GetFileSize, CloseFile, GetEntryType GOT slots
static const u32 g_hk_fs_offsets[5] = {0x1838280u, 0x183825cu, 0x1838258u, 0x1838268u, 0x1838278u};
static u32 g_hk_fs_prev[5];
static u32 g_hk_fs_inst[5];

// route_ticket, route_path, part_resources, read_resource
static const u32 g_hk_fn_offsets[4] = {0x27b34cu, 0x15339cu, 0x288d10u, 0x152960u};
static u32 g_hk_fn_prev[4];
static u32 g_hk_fn_inst[4];

static volatile LONG g_hk_fs_opens = 0;
static volatile LONG g_hk_fs_reads = 0;

static u32 hk_jamcrc32(const char *s) {
    u32 c = 0xffffffffu;
    for (const u8 *p = (const u8 *)s; *p; p++) {
        c ^= *p;
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ ((c & 1u) ? 0xedb88320u : 0u);
    }
    return c;
}

static bool hk_read_arc_mod_hash(const wchar_t *path, u32 *out_hash, u64 *out_size) {
    FILE *fp = _wfopen(path, L"rb");
    if (!fp) return false;
    _fseeki64(fp, 0, SEEK_END);
    long long fsz = _ftelli64(fp);
    if (fsz < 12) { fclose(fp); return false; }
    _fseeki64(fp, 0, SEEK_SET);
    u8 hdr[12];
    if (fread(hdr, 1, 12, fp) != 12 || hdr[0] != 'A' || hdr[1] != 'R' || hdr[2] != 'C' || hdr[3] != 0) {
        fclose(fp);
        return false;
    }
    u16 count = (u16)hdr[6] | ((u16)hdr[7] << 8);
    if (!count || count > 2048u) { fclose(fp); return false; }
    u8 ent[80];
    u32 found_hash = 0;
    for (u16 i = 0; i < count; i++) {
        if (fread(ent, 1, 80, fp) != 80) break;
        u32 type = (u32)ent[64] | ((u32)ent[65] << 8) | ((u32)ent[66] << 16) | ((u32)ent[67] << 24);
        if (type == HK_ARC_MOD) {
            char name[65];
            memcpy(name, ent, 64);
            name[64] = 0;
            found_hash = hk_jamcrc32(name);
            break;
        }
    }
    fclose(fp);
    if (!found_hash) return false;
    if (out_hash) *out_hash = found_hash;
    if (out_size) *out_size = (u64)fsz;
    return true;
}

static int hk_utf8_encode_cp(u32 cp, char *out, int rem) {
    if (cp < 0x80u && rem >= 1) {
        out[0] = (char)cp;
        return 1;
    } else if (cp < 0x800u && rem >= 2) {
        out[0] = (char)(0xc0u | (cp >> 6));
        out[1] = (char)(0x80u | (cp & 0x3fu));
        return 2;
    } else if (cp < 0x10000u && rem >= 3) {
        out[0] = (char)(0xe0u | (cp >> 12));
        out[1] = (char)(0x80u | ((cp >> 6) & 0x3fu));
        out[2] = (char)(0x80u | (cp & 0x3fu));
        return 3;
    } else if (cp <= 0x10ffffu && rem >= 4) {
        out[0] = (char)(0xf0u | (cp >> 18));
        out[1] = (char)(0x80u | ((cp >> 12) & 0x3fu));
        out[2] = (char)(0x80u | ((cp >> 6) & 0x3fu));
        out[3] = (char)(0x80u | (cp & 0x3fu));
        return 4;
    }
    return 0;
}

static int hk_hex_val(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

static bool hk_read_skin_json_name(const wchar_t *outfit_root, char *out, int outsz) {
    out[0] = 0;
    wchar_t jp[600];
    if (_snwprintf(jp, 600, L"%ls\\skin.json", outfit_root) < 0) return false;
    FILE *fp = _wfopen(jp, L"rb");
    if (!fp) return false;
    char raw[2048];
    size_t n = fread(raw, 1, sizeof(raw) - 1, fp);
    fclose(fp);
    if (!n) return false;
    raw[n] = 0;
    const char *p = raw;
    if (n >= 3 && (u8)p[0] == 0xef && (u8)p[1] == 0xbb && (u8)p[2] == 0xbf) p += 3;
    const char *key = strstr(p, "\"name\"");
    if (!key) return false;
    p = key + 6;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != ':') return false;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != '"') return false;
    p++;
    int oi = 0;
    while (*p && *p != '"' && oi < outsz - 1) {
        if (*p == '\\' && p[1]) {
            p++;
            if (*p == 'u' && p[1] && p[2] && p[3] && p[4]) {
                int h0 = hk_hex_val(p[1]), h1 = hk_hex_val(p[2]), h2 = hk_hex_val(p[3]), h3 = hk_hex_val(p[4]);
                if (h0 >= 0 && h1 >= 0 && h2 >= 0 && h3 >= 0) {
                    u32 cp = (u32)((h0 << 12) | (h1 << 8) | (h2 << 4) | h3);
                    p += 5;
                    oi += hk_utf8_encode_cp(cp, out + oi, outsz - 1 - oi);
                    continue;
                }
            }
            if (*p == 'n' || *p == 'r' || *p == 't') out[oi++] = ' ';
            else out[oi++] = *p;
            p++;
        } else {
            out[oi++] = *p++;
        }
    }
    out[oi] = 0;
    return oi > 0;
}

static bool hk_read_name_txt(const wchar_t *outfit_root, char *out, int outsz) {
    out[0] = 0;
    wchar_t np[600];
    if (_snwprintf(np, 600, L"%ls\\name.txt", outfit_root) < 0) return false;
    FILE *fp = _wfopen(np, L"rb");
    if (!fp) return false;
    u8 raw[256];
    size_t n = fread(raw, 1, sizeof(raw) - 1, fp);
    fclose(fp);
    if (!n) return false;
    raw[n] = 0;
    u8 *p = raw;
    if (n >= 3 && p[0] == 0xef && p[1] == 0xbb && p[2] == 0xbf) p += 3;
    char *nl = strpbrk((char *)p, "\r\n");
    if (nl) *nl = 0;
    if (!p[0]) return false;
    wchar_t tmp[128];
    int wn = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)p, -1, tmp, 128);
    if (wn <= 0) wn = MultiByteToWideChar(936, 0, (const char *)p, -1, tmp, 128);
    if (wn > 0) return hk_wide_to_utf8(tmp, out, outsz);
    return false;
}

static void hk_resolve_outfit_name(const wchar_t *outfit_root, char *out, int outsz) {
    if (hk_read_skin_json_name(outfit_root, out, outsz)) return;
    if (hk_read_name_txt(outfit_root, out, outsz)) return;
    const wchar_t *leaf = wcsrchr(outfit_root, L'\\');
    leaf = leaf ? (leaf + 1) : outfit_root;
    hk_wide_to_utf8(leaf, out, outsz);
}

static void hk_add_builtin(const wchar_t *dir_name, const char *display_name, const char *key, u8 gender) {
    static const wchar_t *const part_names[5] = {L"body.arc", L"arm.arc", L"wst.arc", L"leg.arc", L"helm.arc"};
    if (g_hk_skin_count >= HK_MAX_SKINS) return;
    u32 idx = g_hk_skin_count;
    HkSkinEntry *e = &g_hk_skins[idx];
    memset(e, 0, sizeof(*e));
    u32 saved_files = g_hk_file_count;
    for (u32 slot = 0; slot < 5u; slot++) {
        if (g_hk_file_count >= HK_MAX_FILES) break;
        wchar_t fp[1200];
        if (_snwprintf(fp, 1200, L"%ls\\assets\\%ls\\%ls", g_mod_dir, dir_name, part_names[slot]) < 0) continue;
        u32 hash = 0;
        u64 fsz = 0;
        if (!hk_read_arc_mod_hash(fp, &hash, &fsz)) continue;
        u16 fid = (u16)(g_hk_file_count + 1u);
        HkSkinArc *ar = &g_hk_files[fid];
        memset(ar, 0, sizeof(*ar));
        wcsncpy(ar->full_path, fp, 559);
        ar->mod_hash = hash;
        ar->file_size = fsz;
        ar->skin_idx = (u16)idx;
        ar->slot = (u8)slot;
        e->part_file[slot] = fid;
        e->parts_mask |= (u8)(1u << slot);
        g_hk_file_count++;
    }
    if (!e->parts_mask) {
        g_hk_file_count = saved_files;
        return;
    }
    snprintf(e->key, sizeof(e->key), "%s", key);
    snprintf(e->display_name, sizeof(e->display_name), "%s", display_name);
    e->gender = gender;
    e->is_builtin = 1;
    g_hk_skin_count++;
}

static bool hk_add_wardrobe_look(
    const wchar_t *outfit_root,
    const wchar_t *wardrobe_root,
    const wchar_t *com_dir,
    bool is_male,
    const wchar_t *sub3,
    bool tag_gender
) {
    static const wchar_t *const part_names[5] = {L"body.arc", L"arm.arc", L"wst.arc", L"leg.arc", L"helm.arc"};
    if (g_hk_skin_count >= HK_MAX_SKINS) return false;
    u32 idx = g_hk_skin_count;
    HkSkinEntry *e = &g_hk_skins[idx];
    memset(e, 0, sizeof(*e));
    u32 saved_files = g_hk_file_count;
    for (u32 slot = 0; slot < 5u; slot++) {
        if (g_hk_file_count >= HK_MAX_FILES) break;
        wchar_t fp[640];
        if (_snwprintf(fp, 640, L"%ls\\%ls\\%ls", com_dir, sub3, part_names[slot]) < 0) continue;
        u32 hash = 0;
        u64 fsz = 0;
        if (!hk_read_arc_mod_hash(fp, &hash, &fsz)) continue;
        u16 fid = (u16)(g_hk_file_count + 1u);
        HkSkinArc *ar = &g_hk_files[fid];
        memset(ar, 0, sizeof(*ar));
        wcsncpy(ar->full_path, fp, 559);
        ar->mod_hash = hash;
        ar->file_size = fsz;
        ar->skin_idx = (u16)idx;
        ar->slot = (u8)slot;
        e->part_file[slot] = fid;
        e->parts_mask |= (u8)(1u << slot);
        g_hk_file_count++;
    }
    if (!e->parts_mask) {
        g_hk_file_count = saved_files;
        return false;
    }

    char base_name[112];
    hk_resolve_outfit_name(outfit_root, base_name, sizeof(base_name));
    if (tag_gender) {
        snprintf(e->display_name, sizeof(e->display_name), "%s %s", base_name, is_male ? "[男]" : "[女]");
    } else {
        snprintf(e->display_name, sizeof(e->display_name), "%s", base_name);
    }

    size_t root_len = wcslen(wardrobe_root);
    const wchar_t *rel_w = (wcsncmp(outfit_root, wardrobe_root, root_len) == 0 && outfit_root[root_len] == L'\\')
        ? (outfit_root + root_len + 1)
        : outfit_root;
    char rel_u8[200];
    char sub_u8[16];
    hk_wide_to_utf8(rel_w, rel_u8, sizeof(rel_u8));
    hk_wide_to_utf8(sub3, sub_u8, sizeof(sub_u8));
    snprintf(e->key, sizeof(e->key), "wardrobe:%s:%c:%s", rel_u8, is_male ? 'm' : 'f', sub_u8);
    e->gender = is_male ? 0 : 1;
    e->is_builtin = 0;
    g_hk_skin_count++;
    return true;
}

static void hk_scan_com_pair(const wchar_t *outfit_root, const wchar_t *wardrobe_root, const wchar_t *arc_base) {
    static const wchar_t *const sexes[2] = {L"f", L"m"};
    bool has_sex[2] = {false, false};
    wchar_t sub_found[2][16][8];
    int sub_cnt[2] = {0, 0};

    for (int s = 0; s < 2; s++) {
        wchar_t com_dir[640];
        if (_snwprintf(com_dir, 640, L"%ls\\player\\com\\%ls", arc_base, sexes[s]) < 0) continue;
        if (!hk_dir_exists(com_dir)) continue;
        wchar_t pat[660];
        if (_snwprintf(pat, 660, L"%ls\\*", com_dir) < 0) continue;
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW(pat, &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (wcslen(fd.cFileName) != 3 || fd.cFileName[0] == L'.') continue;
            if (sub_cnt[s] < 16) {
                wcsncpy(sub_found[s][sub_cnt[s]++], fd.cFileName, 7);
                sub_found[s][sub_cnt[s] - 1][7] = 0;
                has_sex[s] = true;
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }

    bool tag_gender = has_sex[0] && has_sex[1];
    for (int s = 0; s < 2; s++) {
        wchar_t com_dir[640];
        if (_snwprintf(com_dir, 640, L"%ls\\player\\com\\%ls", arc_base, sexes[s]) < 0) continue;
        for (int k = 0; k < sub_cnt[s]; k++) {
            hk_add_wardrobe_look(outfit_root, wardrobe_root, com_dir, s == 1, sub_found[s][k], tag_gender);
        }
    }
}

static void hk_scan_dir_rec(const wchar_t *dir, const wchar_t *wardrobe_root, int depth) {
    if (depth > 6 || g_hk_skin_count >= HK_MAX_SKINS) return;
    static const wchar_t *const layouts[3] = {L"arc", L"nativeNX\\arc", L"romfs\\nativeNX\\arc"};
    bool matched = false;
    for (int i = 0; i < 3; i++) {
        wchar_t cand[640];
        if (_snwprintf(cand, 640, L"%ls\\%ls", dir, layouts[i]) < 0) continue;
        if (hk_dir_exists(cand)) {
            hk_scan_com_pair(dir, wardrobe_root, cand);
            matched = true;
        }
    }
    if (matched) return;

    wchar_t pat[660];
    if (_snwprintf(pat, 660, L"%ls\\*", dir) < 0) return;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        wchar_t sub[640];
        if (_snwprintf(sub, 640, L"%ls\\%ls", dir, fd.cFileName) < 0) continue;
        hk_scan_dir_rec(sub, wardrobe_root, depth + 1);
    } while (FindNextFileW(h, &fd) && g_hk_skin_count < HK_MAX_SKINS);
    FindClose(h);
}

static int hk_cmp_skin_entry(const void *a, const void *b) {
    const HkSkinEntry *ea = (const HkSkinEntry *)a;
    const HkSkinEntry *eb = (const HkSkinEntry *)b;
    int c = strcmp(ea->display_name, eb->display_name);
    if (c != 0) return c;
    return strcmp(ea->key, eb->key);
}

static void hk_skins_scan(void) {
    g_hk_skin_count = 0;
    g_hk_file_count = 0;

    // 1. Always add built-in bundled models first (standalone support without hunter-wardrobe)
    hk_add_builtin(L"manuka", "Manuka", "builtin:Manuka", 1);
    hk_add_builtin(L"shinano", "Shinano", "builtin:Shinano", 1);
    u32 builtin_count = g_hk_skin_count;

    // 2. Scan ..\hunter-wardrobe\mods (no dedup against built-ins, alphabetical order)
    wchar_t rm_root[1024];
    wcsncpy(rm_root, g_mod_dir, 1023);
    rm_root[1023] = 0;
    wchar_t *slash = wcsrchr(rm_root, L'\\');
    if (slash) {
        *slash = 0;
        wchar_t hw_mods[1200];
        if (_snwprintf(hw_mods, 1200, L"%ls\\hunter-wardrobe\\mods", rm_root) >= 0 && hk_dir_exists(hw_mods)) {
            hk_scan_dir_rec(hw_mods, hw_mods, 0);
        }
    }

    u32 wardrobe_count = g_hk_skin_count - builtin_count;
    if (wardrobe_count > 1) {
        qsort(&g_hk_skins[builtin_count], wardrobe_count, sizeof(HkSkinEntry), hk_cmp_skin_entry);
    }

    hk_log(HK_LOG_INFO,
           "[housekeeper-skins] scanned %u builtin + %u hunter-wardrobe skin(s) (total=%u files=%u)",
           builtin_count, wardrobe_count, g_hk_skin_count, g_hk_file_count);
    for (u32 i = 0; i < g_hk_skin_count; i++) {
        const HkSkinEntry *s = &g_hk_skins[i];
        hk_log(HK_LOG_INFO, "  skin[%u]: name='%s' builtin=%u gender=%u parts=0x%02x key='%s'",
               i, s->display_name, s->is_builtin, s->gender, s->parts_mask, s->key);
    }
    g_hk_scanned = true;
}

static void hk_skins_ensure_scanned(void) {
    if (!g_hk_scanned) hk_skins_scan();
}

static int hk_skins_find_by_key(const char *key) {
    if (!key || !key[0]) return -1;
    hk_skins_ensure_scanned();
    for (u32 i = 0; i < g_hk_skin_count; i++) {
        if (strcmp(g_hk_skins[i].key, key) == 0) return (int)i;
    }
    for (u32 i = 0; i < g_hk_skin_count; i++) {
        if (strcmp(g_hk_skins[i].display_name, key) == 0) return (int)i;
    }
    return -1;
}

static void hk_skins_clear_bindings(void) {
    memset(g_hk_bind_file, 0, sizeof(g_hk_bind_file));
}

static void hk_skins_prepare_binding(u32 skin_idx) {
    hk_skins_clear_bindings();
    if (skin_idx < g_hk_skin_count) {
        memcpy(g_hk_bind_file, g_hk_skins[skin_idx].part_file, sizeof(g_hk_bind_file));
    }
}

// ---- Thread-safe GOT FS chaining (async loader thread: NEVER call g_api here!) ----
static bool hk_our_handle(u32 h) {
    return (h - HK_SKIN_FILE_TAG) < HK_MAX_HANDLES;
}

static u32 hk_parse_arc_path(const char *s) {
    static const char pfx[] = "app:/nativeNX/arc/hk/";
    const size_t pl = sizeof(pfx) - 1;
    if (strncmp(s, pfx, pl) != 0) return 0;
    const char *d = s + pl;
    if (d[0] < '0' || d[0] > '9' || d[1] < '0' || d[1] > '9' ||
        d[2] < '0' || d[2] > '9' || d[3] < '0' || d[3] > '9') return 0;
    if (strcmp(d + 4, ".arc") != 0) return 0;
    u32 idx = (u32)(d[0] - '0') * 1000u + (u32)(d[1] - '0') * 100u +
              (u32)(d[2] - '0') * 10u + (u32)(d[3] - '0');
    return (idx >= 1u && idx <= g_hk_file_count) ? idx : 0u;
}

static void hk_fs_on_open(HkGuestCpu *c) {
    u32 *r = c->r;
    if (r[2] == 1u && r[0] && r[1]) {
        const char *s = (const char *)hk_g2h(r[1]);
        u32 idx = hk_parse_arc_path(s);
        if (idx) {
            InterlockedIncrement(&g_hk_fs_opens);
            FILE *fp = _wfopen(g_hk_files[idx].full_path, L"rb");
            if (!fp) { r[0] = 0x202u; return; }
            u32 h = 0;
            EnterCriticalSection(&g_hk_cs);
            for (u32 i = 0; i < HK_MAX_HANDLES; i++) {
                if (!g_hk_handles[i].in_use) {
                    g_hk_handles[i].fp = fp;
                    g_hk_handles[i].size = g_hk_files[idx].file_size;
                    g_hk_handles[i].pos = 0;
                    g_hk_handles[i].in_use = 1;
                    h = HK_SKIN_FILE_TAG + i;
                    break;
                }
            }
            LeaveCriticalSection(&g_hk_cs);
            if (!h) { fclose(fp); r[0] = 0x202u; return; }
            *(u32 *)hk_g2h(r[0]) = h;
            r[0] = 0;
            return;
        }
    }
    g_hk_guest_call(c, g_hk_fs_prev[0]);
}

static void hk_fs_on_read(HkGuestCpu *c) {
    u32 *r = c->r;
    if (!hk_our_handle(r[1])) { g_hk_guest_call(c, g_hk_fs_prev[1]); return; }
    u32 slot = r[1] - HK_SKIN_FILE_TAG;
    u64 off = ((u64)r[3] << 32) | (u64)r[2];
    u32 sp = r[13];
    u32 buf_addr = *(u32 *)hk_g2h(sp);
    u32 len = *(u32 *)hk_g2h(sp + 4u);
    u32 got = 0;
    EnterCriticalSection(&g_hk_cs);
    HkOpenFile *of = &g_hk_handles[slot];
    if (of->in_use && of->fp && buf_addr && len) {
        if (off < of->size) {
            u64 rem = of->size - off;
            u32 want = (u64)len < rem ? len : (u32)rem;
            _fseeki64(of->fp, (long long)off, SEEK_SET);
            got = (u32)fread(hk_g2h(buf_addr), 1, want, of->fp);
            of->pos = off + got;
            InterlockedIncrement(&g_hk_fs_reads);
        }
    }
    LeaveCriticalSection(&g_hk_cs);
    if (r[0]) *(u32 *)hk_g2h(r[0]) = got;
    r[0] = 0;
}

static void hk_fs_on_size(HkGuestCpu *c) {
    u32 *r = c->r;
    if (!hk_our_handle(r[1])) { g_hk_guest_call(c, g_hk_fs_prev[2]); return; }
    u32 slot = r[1] - HK_SKIN_FILE_TAG;
    u64 sz = 0;
    EnterCriticalSection(&g_hk_cs);
    if (g_hk_handles[slot].in_use) sz = g_hk_handles[slot].size;
    LeaveCriticalSection(&g_hk_cs);
    if (r[0]) *(u64 *)hk_g2h(r[0]) = sz;
    r[0] = 0;
}

static void hk_fs_on_close(HkGuestCpu *c) {
    u32 h = c->r[0];
    if (!hk_our_handle(h)) { g_hk_guest_call(c, g_hk_fs_prev[3]); return; }
    u32 slot = h - HK_SKIN_FILE_TAG;
    EnterCriticalSection(&g_hk_cs);
    if (g_hk_handles[slot].in_use) {
        if (g_hk_handles[slot].fp) fclose(g_hk_handles[slot].fp);
        g_hk_handles[slot] = (HkOpenFile){0};
    }
    LeaveCriticalSection(&g_hk_cs);
    c->r[0] = 0;
}

static void hk_fs_on_kind(HkGuestCpu *c) {
    u32 *r = c->r;
    if (r[0] && r[1]) {
        const char *s = (const char *)hk_g2h(r[1]);
        if (hk_parse_arc_path(s)) {
            *(u32 *)hk_g2h(r[0]) = 1u;
            r[0] = 0;
            return;
        }
    }
    g_hk_guest_call(c, g_hk_fs_prev[4]);
}

static inline void hk_chain_prev(HkGuestCpu *c, int idx) {
    u32 prev = g_hk_fn_prev[idx];
    if (prev) g_hk_guest_call(c, prev);
    else g_hk_fnhook_call_orig(c, g_base + g_hk_fn_offsets[idx]);
}

static u32 hk_cpu_call1(HkGuestCpu *c, u32 fn, u32 a0) {
    u32 sr[16];
    memcpy(sr, c->r, sizeof(sr));
    c->r[0] = a0;
    g_hk_guest_call(c, fn);
    u32 ret = c->r[0];
    memcpy(c->r, sr, sizeof(sr));
    return ret;
}

static u32 hk_cpu_call2(HkGuestCpu *c, u32 fn, u32 a0, u32 a1) {
    u32 sr[16];
    memcpy(sr, c->r, sizeof(sr));
    c->r[0] = a0;
    c->r[1] = a1;
    g_hk_guest_call(c, fn);
    u32 ret = c->r[0];
    memcpy(c->r, sr, sizeof(sr));
    return ret;
}

static u32 hk_cpu_call3(HkGuestCpu *c, u32 fn, u32 a0, u32 a1, u32 a2) {
    u32 sr[16];
    memcpy(sr, c->r, sizeof(sr));
    c->r[0] = a0;
    c->r[1] = a1;
    c->r[2] = a2;
    g_hk_guest_call(c, fn);
    u32 ret = c->r[0];
    memcpy(c->r, sr, sizeof(sr));
    return ret;
}

static u32 hk_cpu_call4(HkGuestCpu *c, u32 fn, u32 a0, u32 a1, u32 a2, u32 a3) {
    u32 sr[16];
    memcpy(sr, c->r, sizeof(sr));
    c->r[0] = a0;
    c->r[1] = a1;
    c->r[2] = a2;
    c->r[3] = a3;
    g_hk_guest_call(c, fn);
    u32 ret = c->r[0];
    memcpy(c->r, sr, sizeof(sr));
    return ret;
}

static void hk_attach_explicit_resources(HkGuestCpu *c, u32 player, u32 slot, u32 part_unit, u16 fid) {
    if (!part_unit || !fid || fid > g_hk_file_count) return;
    u32 cache = *(u32 *)hk_g2h(g_base + HK_OFF_SRESOURCE_PTR);
    if (!hk_sane(cache)) return;
    u32 vt = *(u32 *)hk_g2h(cache);
    if (!hk_sane(vt)) return;
    u32 query_fn = *(u32 *)hk_g2h(vt + 0x38u);
    if (!query_fn) return;
    u32 hash = g_hk_files[fid].mod_hash;
    if (!hash) return;

    u32 res_model = hk_cpu_call4(c, query_fn, cache, 0u, hash, HK_ARC_MOD);
    if (res_model) {
        hk_cpu_call2(c, g_base + HK_OFF_UNIT_SET_MODEL, part_unit, res_model);
        hk_cpu_call1(c, g_base + HK_OFF_RES_RELEASE, res_model);
    }
    if (slot != 3u) {
        u32 res_chain = hk_cpu_call4(c, query_fn, cache, 0u, hash, HK_ARC_CTC);
        hk_cpu_call2(c, g_base + HK_OFF_UNIT_SET_CHAIN, part_unit, res_chain);
        if (res_chain) hk_cpu_call1(c, g_base + HK_OFF_RES_RELEASE, res_chain);
    }
    u32 res_col = hk_cpu_call4(c, query_fn, cache, 0u, hash, HK_ARC_CCL);
    hk_cpu_call2(c, g_base + HK_OFF_UNIT_SET_COL, part_unit, res_col);
    if (res_col) hk_cpu_call1(c, g_base + HK_OFF_RES_RELEASE, res_col);

    if (slot == 4u) {
        u32 res_extra = hk_cpu_call4(c, query_fn, cache, 0u, hash, HK_ARC_XFS);
        if (res_extra) {
            u32 *slot_ptr = (u32 *)hk_g2h(player + HK_PLAYER_HAIR_EXTRA);
            u32 old = *slot_ptr;
            if (old) hk_cpu_call1(c, g_base + HK_OFF_RES_RELEASE, old);
            *slot_ptr = res_extra;
        }
    }
    if (!g_hk_files[fid].logged_mod) {
        g_hk_files[fid].logged_mod = 1;
        hk_log(HK_LOG_INFO,
               "[housekeeper-skins] attached slot=%u file=%u hash=0x%08x rModel=0x%08x opens=%ld reads=%ld",
               slot, fid, hash, res_model, (long)g_hk_fs_opens, (long)g_hk_fs_reads);
    }
}

// ---- 4 Late HLE fnhook handlers (installed AFTER hunter-wardrobe / counter-support) ----
static void hk_hle_route_ticket(HkGuestCpu *c) {
    u32 actor = c->r[0];
    u32 kind = c->r[2];
    u32 slot = c->r[3];
    if (g_hk_preview_ptr && actor == g_hk_preview_ptr) {
        if ((kind == 42u || kind == 44u) && slot < 5u) {
            u16 fid = g_hk_bind_file[slot];
            if (fid && c->r[13]) {
                *(u32 *)hk_g2h(c->r[13]) = HK_SKIN_MAGIC + (u32)fid;
                hk_log(HK_LOG_INFO, "[housekeeper-skins] ticket actor=0x%08x slot=%u file=%u", actor, slot, fid);
            }
        }
        // ALWAYS bypass hunter-wardrobe / counter-support for our housekeeper guest hunter
        g_hk_fnhook_call_orig(c, g_base + g_hk_fn_offsets[0]);
        return;
    }
    hk_chain_prev(c, 0);
}

static void hk_hle_route_path(HkGuestCpu *c) {
    u32 out = c->r[1];
    u32 kind = c->r[2];
    u32 number = c->r[13] ? *(u32 *)hk_g2h(c->r[13]) : 0u;
    if ((kind == 42u || kind == 44u) && (number & 0xffff0000u) == HK_SKIN_MAGIC) {
        u32 q = number & 0xffffu;
        if (q >= 1u && q <= g_hk_file_count && g_arena) {
            char fmt[4] = "%s";
            char rel[24];
            snprintf(rel, sizeof(rel), "arc\\hk\\%04u", q);
            memcpy(hk_g2h(GA_SKIN_FMT), fmt, 3);
            memcpy(hk_g2h(GA_SKIN_REL), rel, strlen(rel) + 1u);
            hk_cpu_call3(c, g_base + HK_OFF_MT_STR_FMT, out, GA_SKIN_FMT, GA_SKIN_REL);
            if (!g_hk_files[q].logged_path) {
                g_hk_files[q].logged_path = 1;
                hk_log(HK_LOG_INFO, "[housekeeper-skins] path file=%u rel='%s'", q, rel);
            }
            c->r[0] = 1u;
            return;
        }
    }
    hk_chain_prev(c, 1);
}

static void hk_hle_part_resources(HkGuestCpu *c) {
    u32 actor = c->r[0];
    u32 slot = c->r[1];
    u32 part_unit = c->r[2];
    if (g_hk_preview_ptr && actor == g_hk_preview_ptr) {
        u16 fid = (slot < 5u) ? g_hk_bind_file[slot] : 0u;
        u16 pf = g_hk_active_file;
        u32 ps = g_hk_active_slot;
        u32 pq = g_hk_res_seq;
        g_hk_active_file = fid;
        g_hk_active_slot = slot;
        g_hk_res_seq = 0;

        g_hk_fnhook_call_orig(c, g_base + g_hk_fn_offsets[2]);
        if (fid > 0) {
            hk_attach_explicit_resources(c, actor, slot, part_unit, fid);
        }

        g_hk_active_file = pf;
        g_hk_active_slot = ps;
        g_hk_res_seq = pq;
        return;
    }
    hk_chain_prev(c, 2);
}

static void hk_hle_read_resource(HkGuestCpu *c) {
    if (!g_hk_active_file || g_hk_active_file > g_hk_file_count) {
        hk_chain_prev(c, 3);
        return;
    }
    u32 key = c->r[1];
    u32 type = (key && key <= 0x106d0u) ? *(u32 *)hk_g2h(g_base + 0x15a0ce4u + key * 8u) : 0;
    u32 no = g_hk_res_seq++;
    if (!no) {
        type = HK_ARC_MOD;
    } else if (g_hk_active_slot <= 4u && type != HK_ARC_CTC && type != HK_ARC_CCL && type != HK_ARC_XFS) {
        if (no == 1u && g_hk_active_slot != 3u) type = HK_ARC_CTC;
        else if (g_hk_active_slot == 4u && no == 2u) type = HK_ARC_CCL;
        else if (g_hk_active_slot == 4u && no == 3u) type = HK_ARC_XFS;
    }
    if (type != HK_ARC_MOD && type != HK_ARC_CTC && type != HK_ARC_CCL && type != HK_ARC_XFS) {
        hk_chain_prev(c, 3);
        return;
    }
    u32 hash = g_hk_files[g_hk_active_file].mod_hash;
    u32 cache = *(u32 *)hk_g2h(g_base + HK_OFF_SRESOURCE_PTR);
    u32 vt = hk_sane(cache) ? *(u32 *)hk_g2h(cache) : 0;
    u32 fn = hk_sane(vt) ? *(u32 *)hk_g2h(vt + 0x38u) : 0;
    c->r[0] = (hash && fn) ? hk_cpu_call4(c, fn, cache, 0u, hash, type) : 0u;
}

static void hk_skins_late_init(void) {
    if (g_hk_late_done) return;
    g_hk_late_done = true;
    if (!g_hk_cs_init) {
        InitializeCriticalSection(&g_hk_cs);
        g_hk_cs_init = true;
    }
    hk_skins_ensure_scanned();

    HMODULE exe = GetModuleHandleW(NULL);
    if (!exe) return;
    g_hk_hle_register = (HkHleRegisterFn)(void *)GetProcAddress(exe, "hle_register");
    g_hk_guest_call = (HkGuestCallFn)(void *)GetProcAddress(exe, "guest_call");
    g_hk_fnhook_get = (HkFnHookGetFn)(void *)GetProcAddress(exe, "fnhook_get");
    g_hk_fnhook_set = (HkFnHookSetFn)(void *)GetProcAddress(exe, "fnhook_set");
    g_hk_fnhook_call_orig = (HkFnHookCallOrigFn)(void *)GetProcAddress(exe, "fnhook_call_original");
    if (!g_hk_hle_register || !g_hk_guest_call || !g_hk_fnhook_get ||
        !g_hk_fnhook_set || !g_hk_fnhook_call_orig) {
        hk_log(HK_LOG_ERROR, "[housekeeper-skins] missing Relink hle/fnhook exports");
        return;
    }

    HkGuestFn fns[5] = {hk_fs_on_open, hk_fs_on_read, hk_fs_on_size, hk_fs_on_close, hk_fs_on_kind};
    for (int i = 0; i < 5; i++) {
        g_hk_fs_prev[i] = RD32(g_base + g_hk_fs_offsets[i]);
        char name[48];
        snprintf(name, sizeof(name), "HousekeeperSkins.fs.%d", i);
        g_hk_fs_inst[i] = g_hk_hle_register(name, fns[i]);
        if (!g_hk_fs_prev[i] || !g_hk_fs_inst[i]) {
            hk_log(HK_LOG_ERROR, "[housekeeper-skins] fs bind failed slot=%d", i);
            return;
        }
    }
    for (int i = 0; i < 5; i++) {
        WR32(g_base + g_hk_fs_offsets[i], g_hk_fs_inst[i]);
    }
    g_hk_fs_ready = true;
    hk_log(HK_LOG_INFO, "[housekeeper-skins] fs bound=1 (chained)");
}

static void hk_skins_hook_tick(void) {
    if (g_hk_hle_ready || !g_hk_fs_ready) return;
    bool has_hw = g_api && g_api->mod_loaded && g_api->mod_loaded(g_api, "hunter-wardrobe");
    bool has_cs = g_api && g_api->mod_loaded && g_api->mod_loaded(g_api, "counter-support");
    u32 existing = g_hk_fnhook_get(g_base + g_hk_fn_offsets[0]);
    if (has_hw && !existing && g_frames < 20u) return;
    if (has_cs && g_frames < 20u) return;

    static const char *const names[4] = {"ticket", "path", "part", "res"};
    HkGuestFn fns[4] = {hk_hle_route_ticket, hk_hle_route_path, hk_hle_part_resources, hk_hle_read_resource};
    for (int i = 0; i < 4; i++) {
        u32 addr = g_base + g_hk_fn_offsets[i];
        g_hk_fn_prev[i] = g_hk_fnhook_get(addr);
        char key[48];
        snprintf(key, sizeof(key), "HousekeeperSkins.skin.%s", names[i]);
        g_hk_fn_inst[i] = g_hk_hle_register(key, fns[i]);
        if (!g_hk_fn_inst[i] || !g_hk_fnhook_set(addr, g_hk_fn_inst[i])) {
            hk_log(HK_LOG_ERROR, "[housekeeper-skins] hle hook failed %s @ 0x%08x", names[i], addr);
            return;
        }
    }
    g_hk_hle_ready = true;
    hk_log(HK_LOG_INFO, "[housekeeper-skins] hle hooks installed (prev=%08x/%08x/%08x/%08x)",
           g_hk_fn_prev[0], g_hk_fn_prev[1], g_hk_fn_prev[2], g_hk_fn_prev[3]);
}

static void hk_skins_shutdown(void) {
    if (g_hk_hle_ready && g_hk_fnhook_get && g_hk_fnhook_set) {
        for (int i = 0; i < 4; i++) {
            u32 addr = g_base + g_hk_fn_offsets[i];
            if (g_hk_fn_inst[i] && g_hk_fnhook_get(addr) == g_hk_fn_inst[i]) {
                g_hk_fnhook_set(addr, g_hk_fn_prev[i]);
            }
        }
        g_hk_hle_ready = false;
    }
    if (g_hk_fs_ready && g_api) {
        for (int i = 0; i < 5; i++) {
            if (g_hk_fs_inst[i] && RD32(g_base + g_hk_fs_offsets[i]) == g_hk_fs_inst[i]) {
                WR32(g_base + g_hk_fs_offsets[i], g_hk_fs_prev[i]);
            }
        }
        g_hk_fs_ready = false;
    }
    if (g_hk_cs_init) {
        EnterCriticalSection(&g_hk_cs);
        for (u32 i = 0; i < HK_MAX_HANDLES; i++) {
            if (g_hk_handles[i].in_use && g_hk_handles[i].fp) fclose(g_hk_handles[i].fp);
            g_hk_handles[i] = (HkOpenFile){0};
        }
        LeaveCriticalSection(&g_hk_cs);
        DeleteCriticalSection(&g_hk_cs);
        g_hk_cs_init = false;
    }
    g_hk_late_done = false;
}

#endif
