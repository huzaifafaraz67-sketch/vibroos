#include <stdint.h>
#include <stddef.h>

/* Standalone file server. It lives in a separate Worker/WASM memory.
 * UTF-8 text files, fixed limits, parent-directory validation and atomic rename.
 * Persistence is a host service; all virtual filesystem operations run here.
 */
#define FILES 80
#define PATH_LIMIT 240
#define DATA_LIMIT 16000
#define NOT_FOUND -10
#define EXISTS -11
#define INVALID -12
#define NO_SPACE -13
#define NOT_DIRECTORY -14
#define NOT_EMPTY -15
#define IS_DIRECTORY -16
#define TOO_LARGE -17

typedef struct {
    uint32_t active;
    uint32_t directory;
    uint32_t size;
    uint32_t revision;
    char path[PATH_LIMIT];
    uint8_t data[DATA_LIMIT];
} Node;
static Node nodes[FILES];
static char path_input[PATH_LIMIT];
static char destination[PATH_LIMIT];
static uint8_t data_input[DATA_LIMIT];
static uint32_t revisions;
static char rename_paths[FILES][PATH_LIMIT];

static uint32_t length(const char *s) {
    uint32_t i = 0;
    while (i < PATH_LIMIT && s[i]) i++;
    return i;
}
static int equal(const char *a, const char *b) {
    for (uint32_t i = 0; i < PATH_LIMIT; i++) {
        if (a[i] != b[i]) return 0;
        if (!a[i]) return 1;
    }
    return 0;
}
static void clear(void *ptr, uint32_t size) {
    uint8_t *p = ptr;
    for (uint32_t i = 0; i < size; i++) p[i] = 0;
}
static void bytes_copy(void *dst, const void *src, uint32_t size) {
    uint8_t *d = dst;
    const uint8_t *s = src;
    for (uint32_t i = 0; i < size; i++) d[i] = s[i];
}
static void string_copy(char *dst, const char *src) {
    uint32_t n = length(src);
    bytes_copy(dst, src, n);
    dst[n] = 0;
}
static int valid_path(const char *path) {
    uint32_t n = length(path);
    if (!n || n >= PATH_LIMIT || path[0] != '/') return 0;
    if (n == 1) return 1;
    if (path[n - 1] == '/') return 0;
    uint32_t component = 1;
    for (uint32_t i = 1; i <= n; i++) {
        if (path[i] == '/' || i == n) {
            uint32_t size = i - component;
            if (!size) return 0;
            if (size == 1 && path[component] == '.') return 0;
            if (size == 2 && path[component] == '.' && path[component + 1] == '.') return 0;
            component = i + 1;
        } else {
            if ((uint8_t)path[i] < 32 || path[i] == '\\') return 0;
        }
    }
    return 1;
}
static int find(const char *path) {
    for (uint32_t i = 0; i < FILES; i++) {
        if (nodes[i].active && equal(nodes[i].path, path)) return i;
    }
    return NOT_FOUND;
}
static int parent(const char *path) {
    char p[PATH_LIMIT];
    string_copy(p, path);
    uint32_t n = length(p);
    while (n > 1 && p[n - 1] != '/') n--;
    if (n <= 1) p[1] = 0;
    else p[n - 1] = 0;
    int i = find(p);
    if (i < 0) return i;
    if (!nodes[i].directory) return NOT_DIRECTORY;
    return i;
}
static int child_of(const char *child, const char *p) {
    uint32_t n = length(p);
    if (equal(child, p)) return 0;
    if (n == 1 && p[0] == '/') return child[0] == '/';
    for (uint32_t i = 0; i < n; i++) if (child[i] != p[i]) return 0;
    return child[n] == '/';
}
uintptr_t vfs_path_ptr(void) { return (uintptr_t)path_input; }
uintptr_t vfs_destination_ptr(void) { return (uintptr_t)destination; }
uintptr_t vfs_data_ptr(void) { return (uintptr_t)data_input; }
uint32_t vfs_capacity(void) { return FILES; }
uint32_t vfs_data_limit(void) { return DATA_LIMIT; }
uint32_t vfs_path_limit(void) { return PATH_LIMIT; }

int vfs_lookup(void) {
    if (!valid_path(path_input)) return INVALID;
    return find(path_input);
}
int vfs_create(uint32_t directory) {
    if (!valid_path(path_input) || equal(path_input, "/")) return INVALID;
    if (find(path_input) >= 0) return EXISTS;
    int p = parent(path_input);
    if (p < 0) return p;
    for (uint32_t i = 1; i < FILES; i++) {
        if (nodes[i].active) continue;
        clear(&nodes[i], sizeof(Node));
        nodes[i].active = 1;
        nodes[i].directory = !!directory;
        nodes[i].revision = ++revisions;
        string_copy(nodes[i].path, path_input);
        return i;
    }
    return NO_SPACE;
}
int vfs_write(uint32_t size) {
    if (size > DATA_LIMIT) return TOO_LARGE;
    if (!valid_path(path_input)) return INVALID;
    int i = find(path_input);
    if (i < 0) i = vfs_create(0);
    if (i < 0) return i;
    if (nodes[i].directory) return IS_DIRECTORY;
    /* Validation precedes mutation, including size checks. */
    bytes_copy(nodes[i].data, data_input, size);
    if (nodes[i].size > size) clear(nodes[i].data + size, nodes[i].size - size);
    nodes[i].size = size;
    nodes[i].revision = ++revisions;
    return i;
}
int vfs_read(void) {
    if (!valid_path(path_input)) return INVALID;
    int i = find(path_input);
    if (i < 0) return i;
    if (nodes[i].directory) return IS_DIRECTORY;
    bytes_copy(data_input, nodes[i].data, nodes[i].size);
    return nodes[i].size;
}
int vfs_remove(void) {
    if (!valid_path(path_input) || equal(path_input, "/")) return INVALID;
    int i = find(path_input);
    if (i < 0) return i;
    if (nodes[i].directory) {
        for (uint32_t j = 0; j < FILES; j++) {
            if (nodes[j].active && child_of(nodes[j].path, nodes[i].path)) return NOT_EMPTY;
        }
    }
    clear(&nodes[i], sizeof(Node));
    revisions++;
    return 0;
}
int vfs_rename(void) {
    if (!valid_path(path_input) || !valid_path(destination)) return INVALID;
    if (equal(path_input, "/") || equal(destination, "/")) return INVALID;
    int source = find(path_input);
    if (source < 0) return source;
    if (equal(path_input, destination)) return 0;
    if (find(destination) >= 0) return EXISTS;
    if (child_of(destination, path_input)) return INVALID;
    int p = parent(destination);
    if (p < 0) return p;
    uint32_t source_length = length(path_input);
    uint32_t destination_length = length(destination);
    /* Stage ALL paths before changing anything; collisions are atomic failures. */
    for (uint32_t i = 0; i < FILES; i++) {
        rename_paths[i][0] = 0;
        if (!nodes[i].active) continue;
        int moving = (int)i == source || child_of(nodes[i].path, path_input);
        if (!moving) {
            string_copy(rename_paths[i], nodes[i].path);
            continue;
        }
        uint32_t n = length(nodes[i].path);
        uint32_t size = destination_length + n - source_length;
        if (size >= PATH_LIMIT) return TOO_LARGE;
        bytes_copy(rename_paths[i], destination, destination_length);
        bytes_copy(rename_paths[i] + destination_length, nodes[i].path + source_length, n - source_length);
        rename_paths[i][size] = 0;
    }
    for (uint32_t i = 0; i < FILES; i++) {
        if (!nodes[i].active) continue;
        for (uint32_t j = i + 1; j < FILES; j++) {
            if (nodes[j].active && equal(rename_paths[i], rename_paths[j])) return EXISTS;
        }
    }
    for (uint32_t i = 0; i < FILES; i++) {
        if (!nodes[i].active || equal(rename_paths[i], nodes[i].path)) continue;
        string_copy(nodes[i].path, rename_paths[i]);
        nodes[i].revision = ++revisions;
    }
    return 0;
}
int vfs_node_info(uint32_t i, uint32_t field) {
    if (i >= FILES || !nodes[i].active) return NOT_FOUND;
    switch (field) {
        case 0: return nodes[i].directory;
        case 1: return nodes[i].size;
        case 2: return nodes[i].revision;
        case 3: return (uintptr_t)nodes[i].path;
        case 4: return (uintptr_t)nodes[i].data;
        default: return INVALID;
    }
}
uint32_t vfs_stat(uint32_t field) {
    uint32_t total = 0;
    for (uint32_t i = 0; i < FILES; i++) {
        if (!nodes[i].active) continue;
        if (field == 0) total++;
        if (field == 1) total += nodes[i].size;
    }
    if (field == 2) return revisions;
    return total;
}
void vfs_init(void) {
    clear(nodes, sizeof(nodes));
    clear(path_input, sizeof(path_input));
    clear(destination, sizeof(destination));
    clear(data_input, sizeof(data_input));
    revisions = 1;
    nodes[0].active = 1;
    nodes[0].directory = 1;
    nodes[0].revision = 1;
    string_copy(nodes[0].path, "/");
}

/* Versioned snapshots. Host transfers bytes; WASM validates them. */
static uint8_t snapshot[16 + sizeof(nodes)];
static uint32_t hash_bytes(const uint8_t *p, uint32_t n) {
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}
static void write_u32(uint8_t *p, uint32_t v) {
    for (uint32_t i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (i * 8));
}
static uint32_t read_u32(const uint8_t *p) {
    uint32_t v = 0;
    for (uint32_t i = 0; i < 4; i++) v |= (uint32_t)p[i] << (i * 8);
    return v;
}
uintptr_t vfs_snapshot_ptr(void) { return (uintptr_t)snapshot; }
uint32_t vfs_snapshot_capacity(void) { return sizeof(snapshot); }
uint32_t vfs_snapshot_export(void) {
    write_u32(snapshot, 0x33534256);
    write_u32(snapshot + 4, sizeof(nodes));
    write_u32(snapshot + 8, revisions);
    bytes_copy(snapshot + 16, nodes, sizeof(nodes));
    write_u32(snapshot + 12, hash_bytes(snapshot + 16, sizeof(nodes)));
    return sizeof(snapshot);
}
int vfs_snapshot_import(uint32_t size) {
    if (size != sizeof(snapshot) || read_u32(snapshot) != 0x33534256) return INVALID;
    if (read_u32(snapshot + 4) != sizeof(nodes)) return INVALID;
    if (read_u32(snapshot + 12) != hash_bytes(snapshot + 16, sizeof(nodes))) return INVALID;
    Node *staged = (Node *)(void *)(snapshot + 16);
    if (staged[0].active != 1 || staged[0].directory != 1 || !equal(staged[0].path,"/")) return INVALID;
    for (uint32_t i = 0; i < FILES; i++) {
        Node *n = &staged[i];
        if (n->active > 1 || n->directory > 1 || n->size > DATA_LIMIT) return INVALID;
        if (!n->active) continue;
        if (!valid_path(n->path)) return INVALID;
        if (n->directory && n->size) return INVALID;
        for (uint32_t j = i + 1; j < FILES; j++) {
            if (staged[j].active && equal(n->path,staged[j].path)) return INVALID;
        }
        if (i == 0) continue;
        char p[PATH_LIMIT];
        string_copy(p,n->path);
        uint32_t len = length(p);
        while (len > 1 && p[len - 1] != '/') len--;
        if (len <= 1) p[1] = 0; else p[len - 1] = 0;
        int found = 0;
        for (uint32_t j = 0; j < FILES; j++) {
            if (staged[j].active && staged[j].directory && equal(staged[j].path,p)) found = 1;
        }
        if (!found) return INVALID;
    }
    bytes_copy(nodes,staged,sizeof(nodes));
    revisions = read_u32(snapshot + 8);
    return 0;
}
