#ifdef _WIN32
    #define __USE_MINGW_ANSI_STDIO 1
    #define WIN32_LEAN_AND_MEAN
    #include <winsock2.h>
    #include <ws2tcpip.h>
    #include <direct.h>
    #include <io.h>
    #include <fcntl.h>
    typedef SOCKET socket_t;
    #define INVALID_SOCK INVALID_SOCKET
    #define close_socket closesocket
    #define strncasecmp _strnicmp
    #define strcasecmp _stricmp
#else
    #define _POSIX_C_SOURCE 200809L
    #include <sys/socket.h>
    #include <sys/time.h>
    #include <netinet/in.h>
    #include <unistd.h>
    #include <strings.h>
    #include <signal.h>
    #include <pthread.h>
    typedef int socket_t;
    #define INVALID_SOCK (-1)
    #define close_socket close
#endif

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <ctype.h>
#include <limits.h>
#include <errno.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

#define MAX_INPUT        (2 * 1024 * 1024)
#define MAX_NAME         255
#define MAX_UPLOAD       (100LL * 1024LL * 1024LL)
#define MAX_STORAGE      (1LL * 1024LL * 1024LL * 1024LL)
#define MAX_PREVIEW_READ (10LL * 1024LL * 1024LL)
#define STREAM_BUF_SIZE  8192
#define CHUNK_SIZE       32768
#define IST_OFFSET_SEC   (5 * 3600 + 30 * 60)

char data_root[PATH_MAX];
char users_db_path[PATH_MAX];
char sessions_db_path[PATH_MAX];
char vaults_root[PATH_MAX];
int is_standalone = 0;

#ifndef _WIN32
static pthread_mutex_t users_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t sessions_mutex = PTHREAD_MUTEX_INITIALIZER;
#define LOCK_USERS()      pthread_mutex_lock(&users_mutex)
#define UNLOCK_USERS()    pthread_mutex_unlock(&users_mutex)
#define LOCK_SESSIONS()   pthread_mutex_lock(&sessions_mutex)
#define UNLOCK_SESSIONS() pthread_mutex_unlock(&sessions_mutex)
#else
#define LOCK_USERS()      ((void)0)
#define UNLOCK_USERS()    ((void)0)
#define LOCK_SESSIONS()   ((void)0)
#define UNLOCK_SESSIONS() ((void)0)
#endif

typedef struct {
    char username[64];
    char display_name[64];
    char bio[256];
    char created_at[40];
    char last_login[40];
    char salt[33];
    char hash[65];
} UserRecord;

typedef struct {
    long long total_bytes;
    long long file_count;
    long long folder_count;
    long long docs_count;
    long long code_count;
    long long media_count;
    long long other_count;
    long long docs_bytes;
    long long code_bytes;
    long long media_bytes;
    long long other_bytes;
} VaultStats;

int make_dir(const char *path) {
#ifdef _WIN32
    return _mkdir(path);
#else
    return mkdir(path, 0755);
#endif
}

int remove_file(const char *path) {
#ifdef _WIN32
    return _unlink(path);
#else
    return unlink(path);
#endif
}

int remove_dir(const char *path) {
#ifdef _WIN32
    return _rmdir(path);
#else
    return rmdir(path);
#endif
}

int seek_file_64(FILE *fp, long long offset) {
#ifdef _WIN32
    return _fseeki64(fp, offset, SEEK_SET);
#else
    return fseeko(fp, (off_t)offset, SEEK_SET);
#endif
}

int get_path_stat(const char *path, struct stat *info, int *is_symlink) {
    if (is_symlink) *is_symlink = 0;
#ifdef _WIN32
    return stat(path, info);
#else
    if (lstat(path, info) != 0) return -1;
    if (is_symlink && S_ISLNK(info->st_mode)) *is_symlink = 1;
    return 0;
#endif
}

int join_path(char *dest, size_t size, const char *dir, const char *name) {
    size_t dlen = strlen(dir);
    size_t nlen = strlen(name);
    if (dlen + nlen + 2 > size) return 0;
    memcpy(dest, dir, dlen);
    dest[dlen] = '/';
    memcpy(dest + dlen + 1, name, nlen + 1);
    return 1;
}

char *my_strdup(const char *s) {
    size_t len = strlen(s) + 1;
    char *copy = (char *)malloc(len);
    if (copy) memcpy(copy, s, len);
    return copy;
}

char *my_strtok_r(char *str, const char *delim, char **saveptr) {
    char *start = str ? str : *saveptr;
    if (!start) return NULL;
    start += strspn(start, delim);
    if (*start == '\0') {
        *saveptr = NULL;
        return NULL;
    }
    char *end = start + strcspn(start, delim);
    if (*end != '\0') {
        *end = '\0';
        *saveptr = end + 1;
    } else {
        *saveptr = NULL;
    }
    return start;
}

void format_ist_time(time_t raw, char *buf, size_t size, int with_seconds) {
    time_t ist = raw + IST_OFFSET_SEC;
    struct tm tm_buf;
    struct tm *tm_info = NULL;

#ifdef _WIN32
    struct tm *tmp = gmtime(&ist);
    if (tmp) {
        tm_buf = *tmp;
        tm_info = &tm_buf;
    }
#else
    tm_info = gmtime_r(&ist, &tm_buf);
#endif

    if (!tm_info) {
        snprintf(buf, size, "Unknown");
        return;
    }

    int hour24 = tm_info->tm_hour;
    int hour12 = hour24 % 12;
    if (hour12 == 0) hour12 = 12;
    const char *ampm = (hour24 >= 12) ? "PM" : "AM";

    if (with_seconds) {
        snprintf(buf, size, "%02d/%02d/%04d, %02d:%02d:%02d %s IST",
                 tm_info->tm_mday, tm_info->tm_mon + 1, tm_info->tm_year + 1900,
                 hour12, tm_info->tm_min, tm_info->tm_sec, ampm);
    } else {
        snprintf(buf, size, "%02d/%02d/%04d, %02d:%02d %s IST",
                 tm_info->tm_mday, tm_info->tm_mon + 1, tm_info->tm_year + 1900,
                 hour12, tm_info->tm_min, ampm);
    }
}

void current_timestamp(char *buf, size_t size) { format_ist_time(time(NULL), buf, size, 0); }
void current_timestamp_sec(char *buf, size_t size) { format_ist_time(time(NULL), buf, size, 1); }

typedef struct {
    uint32_t state[8];
    uint64_t bitlen;
    uint8_t data[64];
    size_t datalen;
} SHA256_CTX;

static const uint32_t sha256_k[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

#define ROTR32(a, b) (((a) >> (b)) | ((a) << (32 - (b))))

void sha256_transform(SHA256_CTX *ctx, const uint8_t data[]) {
    uint32_t m[64], a, b, c, d, e, f, g, h, t1, t2;
    for (int i = 0, j = 0; i < 16; ++i, j += 4) {
        m[i] = ((uint32_t)data[j] << 24) | ((uint32_t)data[j + 1] << 16) |
               ((uint32_t)data[j + 2] << 8) | ((uint32_t)data[j + 3]);
    }
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = ROTR32(m[i - 15], 7) ^ ROTR32(m[i - 15], 18) ^ (m[i - 15] >> 3);
        uint32_t s1 = ROTR32(m[i - 2], 17) ^ ROTR32(m[i - 2], 19) ^ (m[i - 2] >> 10);
        m[i] = m[i - 16] + s0 + m[i - 7] + s1;
    }
    a = ctx->state[0]; b = ctx->state[1]; c = ctx->state[2]; d = ctx->state[3];
    e = ctx->state[4]; f = ctx->state[5]; g = ctx->state[6]; h = ctx->state[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t S1 = ROTR32(e, 6) ^ ROTR32(e, 11) ^ ROTR32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        t1 = h + S1 + ch + sha256_k[i] + m[i];
        uint32_t S0 = ROTR32(a, 2) ^ ROTR32(a, 13) ^ ROTR32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    ctx->state[0] += a; ctx->state[1] += b; ctx->state[2] += c; ctx->state[3] += d;
    ctx->state[4] += e; ctx->state[5] += f; ctx->state[6] += g; ctx->state[7] += h;
}

void sha256_init(SHA256_CTX *ctx) {
    ctx->datalen = 0; ctx->bitlen = 0;
    ctx->state[0] = 0x6a09e667; ctx->state[1] = 0xbb67ae85;
    ctx->state[2] = 0x3c6ef372; ctx->state[3] = 0xa54ff53a;
    ctx->state[4] = 0x510e527f; ctx->state[5] = 0x9b05688c;
    ctx->state[6] = 0x1f83d9ab; ctx->state[7] = 0x5be0cd19;
}

void sha256_update(SHA256_CTX *ctx, const uint8_t data[], size_t len) {
    for (size_t i = 0; i < len; ++i) {
        ctx->data[ctx->datalen++] = data[i];
        if (ctx->datalen == 64) {
            sha256_transform(ctx, ctx->data);
            ctx->bitlen += 512;
            ctx->datalen = 0;
        }
    }
}

void sha256_final(SHA256_CTX *ctx, uint8_t hash[32]) {
    size_t i = ctx->datalen;
    ctx->data[i++] = 0x80;
    if (i > 56) {
        while (i < 64) ctx->data[i++] = 0x00;
        sha256_transform(ctx, ctx->data);
        i = 0;
    }
    while (i < 56) ctx->data[i++] = 0x00;
    ctx->bitlen += ctx->datalen * 8;
    for (int j = 0; j < 8; ++j) ctx->data[63 - j] = (uint8_t)(ctx->bitlen >> (j * 8));
    sha256_transform(ctx, ctx->data);
    for (int j = 0; j < 4; ++j) {
        for (int k = 0; k < 8; ++k) hash[k * 4 + j] = (uint8_t)((ctx->state[k] >> (24 - j * 8)) & 0xff);
    }
}

void hash_password_hex(const char *salt, const char *password, char out_hex[65]) {
    SHA256_CTX ctx;
    uint8_t digest[32];
    sha256_init(&ctx);
    sha256_update(&ctx, (const uint8_t *)salt, strlen(salt));
    sha256_update(&ctx, (const uint8_t *)":", 1);
    sha256_update(&ctx, (const uint8_t *)password, strlen(password));
    sha256_final(&ctx, digest);
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 32; ++i) {
        out_hex[i * 2] = hex[(digest[i] >> 4) & 0x0f];
        out_hex[i * 2 + 1] = hex[digest[i] & 0x0f];
    }
    out_hex[64] = '\0';
}

void generate_random_hex(char *out, size_t bytes) {
    static const char hex[] = "0123456789abcdef";
    uint8_t raw[32];
    if (bytes > sizeof(raw)) bytes = sizeof(raw);
    int got_urandom = 0;
#ifndef _WIN32
    FILE *ur = fopen("/dev/urandom", "rb");
    if (ur) {
        if (fread(raw, 1, bytes, ur) == bytes) got_urandom = 1;
        fclose(ur);
    }
#endif
    if (!got_urandom) {
        static unsigned int seed_counter = 1;
        unsigned int seed = (unsigned int)time(NULL) ^ (unsigned int)clock() ^ (seed_counter++ * 2654435761U);
        srand(seed);
        for (size_t i = 0; i < bytes; ++i) raw[i] = (uint8_t)(rand() & 0xff);
    }
    for (size_t i = 0; i < bytes; ++i) {
        out[i * 2] = hex[(raw[i] >> 4) & 0x0f];
        out[i * 2 + 1] = hex[raw[i] & 0x0f];
    }
    out[bytes * 2] = '\0';
}

typedef struct {
    socket_t fd;
    FILE *fp;
    unsigned char buf[STREAM_BUF_SIZE];
    size_t pos;
    size_t len;
} StreamReader;

void reader_init_fp(StreamReader *r, FILE *fp) { r->fd = INVALID_SOCK; r->fp = fp; r->pos = 0; r->len = 0; }
void reader_init_fd(StreamReader *r, socket_t fd) { r->fd = fd; r->fp = NULL; r->pos = 0; r->len = 0; }

size_t reader_read(StreamReader *r, void *dest, size_t count) {
    size_t total = 0;
    unsigned char *out = (unsigned char *)dest;
    while (total < count) {
        if (r->pos < r->len) {
            size_t avail = r->len - r->pos;
            size_t take = (count - total < avail) ? (count - total) : avail;
            memcpy(out + total, r->buf + r->pos, take);
            r->pos += take;
            total += take;
        } else {
            long long n = r->fp ? (long long)fread(r->buf, 1, sizeof(r->buf), r->fp)
                               : (long long)recv(r->fd, (char *)r->buf, (int)sizeof(r->buf), 0);
            if (n <= 0) break;
            r->pos = 0;
            r->len = (size_t)n;
        }
    }
    return total;
}

int reader_read_line(StreamReader *r, char *line, size_t max_len) {
    size_t i = 0;
    unsigned char c;
    while (i + 1 < max_len) {
        if (reader_read(r, &c, 1) != 1) {
            if (i == 0) return -1;
            break;
        }
        line[i++] = (char)c;
        if (c == '\n') break;
    }
    line[i] = '\0';
    return (int)i;
}

typedef struct {
    socket_t fd;
    FILE *fp;
} StreamWriter;

void writer_init_fp(StreamWriter *w, FILE *fp) { w->fd = INVALID_SOCK; w->fp = fp; }
void writer_init_fd(StreamWriter *w, socket_t fd) { w->fd = fd; w->fp = NULL; }

int write_all(StreamWriter *w, const void *data, size_t len) {
    const char *p = (const char *)data;
    size_t sent = 0;
    while (sent < len) {
        if (w->fp) {
            size_t n = fwrite(p + sent, 1, len - sent, w->fp);
            if (n == 0) return 0;
            sent += n;
        } else if (w->fd != INVALID_SOCK) {
            int chunk = (len - sent > 65536) ? 65536 : (int)(len - sent);
            long long n = (long long)send(w->fd, p + sent, chunk, 0);
            if (n <= 0) return 0;
            sent += (size_t)n;
        } else return 0;
    }
    if (w->fp) fflush(w->fp);
    return 1;
}

int write_str(StreamWriter *w, const char *s) { return write_all(w, s, strlen(s)); }

void send_status_if_standalone(StreamWriter *out, const char *status) {
    if (is_standalone) {
        char hdr[128];
        snprintf(hdr, sizeof(hdr), "HTTP/1.1 %s\r\nConnection: close\r\n", status);
        write_str(out, hdr);
    } else if (strncmp(status, "200", 3) != 0) {
        char hdr[128];
        snprintf(hdr, sizeof(hdr), "Status: %s\r\n", status);
        write_str(out, hdr);
    }
}

void response_header(StreamWriter *out) {
    send_status_if_standalone(out, "200 OK");
    write_str(out, "Content-Type: application/json; charset=utf-8\r\n");
    write_str(out, "Cache-Control: no-store\r\n\r\n");
}

void json_string(StreamWriter *out, const char *s) {
    if (!s) s = "";
    char buf[512];
    size_t idx = 0;
    buf[idx++] = '"';
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (idx > sizeof(buf) - 8) { write_all(out, buf, idx); idx = 0; }
        if (c == '"' || c == '\\') { buf[idx++] = '\\'; buf[idx++] = (char)c; }
        else if (c == '\n') { buf[idx++] = '\\'; buf[idx++] = 'n'; }
        else if (c == '\r') { buf[idx++] = '\\'; buf[idx++] = 'r'; }
        else if (c == '\t') { buf[idx++] = '\\'; buf[idx++] = 't'; }
        else if (c >= 32) buf[idx++] = (char)c;
    }
    buf[idx++] = '"';
    write_all(out, buf, idx);
}

void error_response(StreamWriter *out, const char *message) {
    write_str(out, "{\"error\":");
    json_string(out, message);
    write_str(out, "}");
}

void url_decode(char *dest, size_t dest_size, const char *src) {
    if (dest_size == 0) return;
    size_t out_idx = 0;
    while (*src && out_idx + 1 < dest_size) {
        if (*src == '%' && isxdigit((unsigned char)src[1]) && isxdigit((unsigned char)src[2])) {
            char hex[3] = {src[1], src[2], '\0'};
            dest[out_idx++] = (char)strtol(hex, NULL, 16);
            src += 3;
        } else if (*src == '+') { dest[out_idx++] = ' '; src++; }
        else dest[out_idx++] = *src++;
    }
    dest[out_idx] = '\0';
}

void get_parameter(const char *data, const char *key, char *output, size_t size) {
    if (size == 0) return;
    output[0] = '\0';
    if (!data) return;
    char *copy = my_strdup(data);
    if (!copy) return;
    char *save = NULL;
    char *part = my_strtok_r(copy, "&", &save);
    while (part) {
        char *equal = strchr(part, '=');
        if (equal) {
            *equal = '\0';
            if (strcmp(part, key) == 0) { url_decode(output, size, equal + 1); break; }
        }
        part = my_strtok_r(NULL, "&", &save);
    }
    free(copy);
}

void sanitize_field(const char *raw, char *out, size_t size) {
    if (!raw || size == 0) { if (size > 0) out[0] = '\0'; return; }
    size_t j = 0;
    for (size_t i = 0; raw[i] && j + 1 < size; ++i) {
        unsigned char c = (unsigned char)raw[i];
        if (c == '|' || c == '\r' || c == '\n' || c < 32) continue;
        out[j++] = (char)c;
    }
    out[j] = '\0';
}

int normalize_username(const char *raw, char *out, size_t size) {
    if (!raw || size < 4) return 0;
    size_t len = strlen(raw);
    if (len < 3 || len > 32 || len + 1 > size) return 0;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)raw[i];
        if (isalnum(c)) out[i] = (char)tolower(c);
        else if (c == '_' || c == '-') out[i] = (char)c;
        else return 0;
    }
    out[len] = '\0';
    return 1;
}

int parse_user_line(char *line, UserRecord *rec) {
    size_t l = strlen(line);
    while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = '\0';
    char *fields[7];
    int count = 0;
    char *p = line;
    fields[count++] = p;
    while (*p && count < 7) {
        if (*p == '|') { *p = '\0'; fields[count++] = p + 1; }
        p++;
    }
    if (count < 7) return 0;
    snprintf(rec->username, sizeof(rec->username), "%s", fields[0]);
    snprintf(rec->display_name, sizeof(rec->display_name), "%s", fields[1]);
    snprintf(rec->bio, sizeof(rec->bio), "%s", fields[2]);
    snprintf(rec->created_at, sizeof(rec->created_at), "%s", fields[3]);
    snprintf(rec->last_login, sizeof(rec->last_login), "%s", fields[4]);
    snprintf(rec->salt, sizeof(rec->salt), "%s", fields[5]);
    snprintf(rec->hash, sizeof(rec->hash), "%s", fields[6]);
    return 1;
}

static int find_user_record_unlocked(const char *username, UserRecord *out_rec) {
    FILE *fp = fopen(users_db_path, "r");
    if (!fp) return 0;
    char line[1024];
    int found = 0;
    UserRecord rec;
    while (fgets(line, sizeof(line), fp)) {
        if (parse_user_line(line, &rec) && strcmp(rec.username, username) == 0) {
            if (out_rec) *out_rec = rec;
            found = 1;
            break;
        }
    }
    fclose(fp);
    return found;
}

int find_user_record(const char *username, UserRecord *out_rec) {
    LOCK_USERS();
    int found = find_user_record_unlocked(username, out_rec);
    UNLOCK_USERS();
    return found;
}

void ensure_user_vault(const char *username) {
    char vault[PATH_MAX];
    if (!join_path(vault, sizeof(vault), vaults_root, username)) return;
    struct stat info;
    if (stat(vault, &info) != 0) make_dir(vault);
}

int create_user_account(const char *username, const char *display_name, const char *bio, const char *password) {
    char clean_dn[64], clean_bio[256], ts[40], salt[33], hash[65];
    sanitize_field(display_name, clean_dn, sizeof(clean_dn));
    if (clean_dn[0] == '\0') snprintf(clean_dn, sizeof(clean_dn), "%s", username);
    sanitize_field(bio, clean_bio, sizeof(clean_bio));
    if (clean_bio[0] == '\0') snprintf(clean_bio, sizeof(clean_bio), "General");
    current_timestamp(ts, sizeof(ts));
    generate_random_hex(salt, 16);
    hash_password_hex(salt, password, hash);

    LOCK_USERS();
    if (find_user_record_unlocked(username, NULL)) { UNLOCK_USERS(); return -1; }
    FILE *fp = fopen(users_db_path, "a");
    if (!fp) { UNLOCK_USERS(); return -2; }
    fprintf(fp, "%s|%s|%s|%s|%s|%s|%s\n", username, clean_dn, clean_bio, ts, ts, salt, hash);
    fflush(fp);
    fclose(fp);
    UNLOCK_USERS();
    ensure_user_vault(username);
    return 0;
}

int modify_or_delete_user_record(const char *username, int delete_user, const char *new_dn,
                                 const char *new_bio, const char *new_last_login,
                                 const char *new_salt, const char *new_hash) {
    LOCK_USERS();
    FILE *fp = fopen(users_db_path, "r");
    if (!fp) { UNLOCK_USERS(); return 0; }
    char tmp_path[PATH_MAX];
    if (!join_path(tmp_path, sizeof(tmp_path), data_root, "users.tmp")) { fclose(fp); UNLOCK_USERS(); return 0; }
    FILE *out = fopen(tmp_path, "w");
    if (!out) { fclose(fp); UNLOCK_USERS(); return 0; }
    char line[1024];
    int updated = 0;
    UserRecord rec;
    while (fgets(line, sizeof(line), fp)) {
        if (!parse_user_line(line, &rec)) continue;
        if (strcmp(rec.username, username) == 0) {
            updated = 1;
            if (delete_user) continue;
            if (new_dn && new_dn[0] != '\0') sanitize_field(new_dn, rec.display_name, sizeof(rec.display_name));
            if (new_bio) {
                sanitize_field(new_bio, rec.bio, sizeof(rec.bio));
                if (rec.bio[0] == '\0') snprintf(rec.bio, sizeof(rec.bio), "General");
            }
            if (new_last_login && new_last_login[0] != '\0') snprintf(rec.last_login, sizeof(rec.last_login), "%s", new_last_login);
            if (new_salt && new_hash && new_salt[0] != '\0' && new_hash[0] != '\0') {
                snprintf(rec.salt, sizeof(rec.salt), "%s", new_salt);
                snprintf(rec.hash, sizeof(rec.hash), "%s", new_hash);
            }
        }
        fprintf(out, "%s|%s|%s|%s|%s|%s|%s\n", rec.username, rec.display_name, rec.bio, rec.created_at, rec.last_login, rec.salt, rec.hash);
    }
    fclose(fp); fflush(out); fclose(out);
    remove_file(users_db_path);
    rename(tmp_path, users_db_path);
    UNLOCK_USERS();
    return updated;
}

void create_session_token(const char *username, char token_out[65]) {
    generate_random_hex(token_out, 32);
    char ts[40];
    current_timestamp_sec(ts, sizeof(ts));
    LOCK_SESSIONS();
    FILE *fp = fopen(sessions_db_path, "a");
    if (fp) { fprintf(fp, "%s|%s|%s\n", token_out, username, ts); fflush(fp); fclose(fp); }
    UNLOCK_SESSIONS();
}

int validate_session_token(const char *token, char *username_out, size_t u_size) {
    if (!token || strlen(token) != 64) return 0;
    for (size_t i = 0; i < 64; ++i) if (!isxdigit((unsigned char)token[i])) return 0;
    LOCK_SESSIONS();
    FILE *fp = fopen(sessions_db_path, "r");
    if (!fp) { UNLOCK_SESSIONS(); return 0; }
    char line[256];
    int valid = 0;
    while (fgets(line, sizeof(line), fp)) {
        size_t l = strlen(line);
        while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = '\0';
        char *p1 = strchr(line, '|');
        if (!p1) continue;
        *p1 = '\0';
        char *p2 = strchr(p1 + 1, '|');
        if (p2) *p2 = '\0';
        if (strcmp(line, token) == 0 && normalize_username(p1 + 1, username_out, u_size)) { valid = 1; break; }
    }
    fclose(fp);
    UNLOCK_SESSIONS();
    return valid;
}

void destroy_session_token(const char *token) {
    if (!token || token[0] == '\0') return;
    LOCK_SESSIONS();
    FILE *fp = fopen(sessions_db_path, "r");
    if (!fp) { UNLOCK_SESSIONS(); return; }
    char tmp_path[PATH_MAX];
    if (!join_path(tmp_path, sizeof(tmp_path), data_root, "sessions.tmp")) { fclose(fp); UNLOCK_SESSIONS(); return; }
    FILE *out = fopen(tmp_path, "w");
    if (!out) { fclose(fp); UNLOCK_SESSIONS(); return; }
    char line[256];
    size_t tlen = strlen(token);
    while (fgets(line, sizeof(line), fp)) {
        if (strncmp(line, token, tlen) == 0 && line[tlen] == '|') continue;
        fputs(line, out);
    }
    fclose(fp); fflush(out); fclose(out);
    remove_file(sessions_db_path);
    rename(tmp_path, sessions_db_path);
    UNLOCK_SESSIONS();
}

void destroy_all_user_sessions(const char *username) {
    LOCK_SESSIONS();
    FILE *fp = fopen(sessions_db_path, "r");
    if (!fp) { UNLOCK_SESSIONS(); return; }
    char tmp_path[PATH_MAX];
    if (!join_path(tmp_path, sizeof(tmp_path), data_root, "sessions.tmp")) { fclose(fp); UNLOCK_SESSIONS(); return; }
    FILE *out = fopen(tmp_path, "w");
    if (!out) { fclose(fp); UNLOCK_SESSIONS(); return; }
    char line[256];
    size_t ulen = strlen(username);
    while (fgets(line, sizeof(line), fp)) {
        char *p1 = strchr(line, '|');
        if (p1 && strncmp(p1 + 1, username, ulen) == 0 && p1[1 + ulen] == '|') continue;
        fputs(line, out);
    }
    fclose(fp); fflush(out); fclose(out);
    remove_file(sessions_db_path);
    rename(tmp_path, sessions_db_path);
    UNLOCK_SESSIONS();
}

void ensure_data_stores(const char *default_base) {
    const char *env_dir = getenv("DATA_DIR");
    if (env_dir && env_dir[0] != '\0') snprintf(data_root, sizeof(data_root), "%s", env_dir);
    else if (!join_path(data_root, sizeof(data_root), default_base, "data")) { fprintf(stderr, "Data path too long\n"); exit(1); }
    struct stat info;
    if (stat(data_root, &info) != 0) make_dir(data_root);
    if (!join_path(users_db_path, sizeof(users_db_path), data_root, "users.db") ||
        !join_path(sessions_db_path, sizeof(sessions_db_path), data_root, "sessions.db") ||
        !join_path(vaults_root, sizeof(vaults_root), data_root, "vaults")) { fprintf(stderr, "Store path too long\n"); exit(1); }
    if (stat(vaults_root, &info) != 0) make_dir(vaults_root);
}

int valid_name(const char *name) {
    if (!name) return 0;
    size_t len = strlen(name);
    if (len == 0 || len > MAX_NAME) return 0;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) return 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c < 32 || c == 127 || c == '/' || c == '\\' || c == '|') return 0;
    }
    return 1;
}

int resolve_user_dir(const char *username, char *resolved, size_t size, const char *subpath) {
    char user_base[PATH_MAX];
    if (!join_path(user_base, sizeof(user_base), vaults_root, username)) return 0;
    if (!subpath || subpath[0] == '\0') {
        size_t blen = strlen(user_base);
        if (blen + 1 > size) return 0;
        memcpy(resolved, user_base, blen + 1);
        return 1;
    }
    if (subpath[0] == '/' || strstr(subpath, "..") != NULL || strchr(subpath, '\\') != NULL) return 0;
    char *copy = my_strdup(subpath);
    if (!copy) return 0;
    char *save = NULL;
    char *seg = my_strtok_r(copy, "/", &save);
    while (seg) {
        if (!valid_name(seg)) { free(copy); return 0; }
        seg = my_strtok_r(NULL, "/", &save);
    }
    free(copy);
    return join_path(resolved, size, user_base, subpath);
}

long long calc_dir_bytes(const char *dir_path) {
    DIR *dir = opendir(dir_path);
    if (!dir) return 0;
    long long sum = 0;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.') continue;
        char child[PATH_MAX];
        if (!join_path(child, sizeof(child), dir_path, entry->d_name)) continue;
        struct stat info;
        int is_sym = 0;
        if (get_path_stat(child, &info, &is_sym) != 0 || is_sym) continue;
        if (S_ISDIR(info.st_mode)) sum += calc_dir_bytes(child);
        else if (S_ISREG(info.st_mode)) sum += (long long)info.st_size;
    }
    closedir(dir);
    return sum;
}

const char *get_mime_type(const char *path) {
    const char *ext = strrchr(path, '.');
    if (!ext) return "application/octet-stream";
    ext++;
    if (strcasecmp(ext, "html") == 0 || strcasecmp(ext, "htm") == 0) return "text/html; charset=utf-8";
    if (strcasecmp(ext, "css") == 0)  return "text/css; charset=utf-8";
    if (strcasecmp(ext, "js") == 0 || strcasecmp(ext, "mjs") == 0) return "application/javascript; charset=utf-8";
    if (strcasecmp(ext, "json") == 0) return "application/json; charset=utf-8";
    if (strcasecmp(ext, "xml") == 0)  return "application/xml; charset=utf-8";
    if (strcasecmp(ext, "pdf") == 0)  return "application/pdf";
    if (strcasecmp(ext, "txt") == 0 || strcasecmp(ext, "md") == 0 || strcasecmp(ext, "log") == 0 ||
        strcasecmp(ext, "csv") == 0 || strcasecmp(ext, "yaml") == 0 || strcasecmp(ext, "yml") == 0 ||
        strcasecmp(ext, "ini") == 0 || strcasecmp(ext, "conf") == 0 || strcasecmp(ext, "c") == 0 ||
        strcasecmp(ext, "h") == 0 || strcasecmp(ext, "cpp") == 0 || strcasecmp(ext, "hpp") == 0 ||
        strcasecmp(ext, "py") == 0 || strcasecmp(ext, "ts") == 0 || strcasecmp(ext, "sh") == 0 ||
        strcasecmp(ext, "sql") == 0 || strcasecmp(ext, "java") == 0 || strcasecmp(ext, "rs") == 0 ||
        strcasecmp(ext, "go") == 0 || strcasecmp(ext, "toml") == 0) return "text/plain; charset=utf-8";
    if (strcasecmp(ext, "png") == 0)  return "image/png";
    if (strcasecmp(ext, "jpg") == 0 || strcasecmp(ext, "jpeg") == 0) return "image/jpeg";
    if (strcasecmp(ext, "gif") == 0)  return "image/gif";
    if (strcasecmp(ext, "webp") == 0) return "image/webp";
    if (strcasecmp(ext, "svg") == 0)  return "image/svg+xml";
    if (strcasecmp(ext, "bmp") == 0)  return "image/bmp";
    if (strcasecmp(ext, "ico") == 0)  return "image/x-icon";
    if (strcasecmp(ext, "mp4") == 0 || strcasecmp(ext, "m4v") == 0) return "video/mp4";
    if (strcasecmp(ext, "webm") == 0) return "video/webm";
    if (strcasecmp(ext, "mov") == 0)  return "video/quicktime";
    if (strcasecmp(ext, "ogv") == 0)  return "video/ogg";
    if (strcasecmp(ext, "mp3") == 0)  return "audio/mpeg";
    if (strcasecmp(ext, "wav") == 0)  return "audio/wav";
    if (strcasecmp(ext, "ogg") == 0)  return "audio/ogg";
    if (strcasecmp(ext, "m4a") == 0)  return "audio/mp4";
    if (strcasecmp(ext, "flac") == 0) return "audio/flac";
    return "application/octet-stream";
}

const char *classify_file_extension(const char *filename) {
    const char *ext = strrchr(filename, '.');
    if (!ext) return "other";
    ext++;
    if (strcasecmp(ext, "txt") == 0 || strcasecmp(ext, "md") == 0 || strcasecmp(ext, "pdf") == 0 ||
        strcasecmp(ext, "doc") == 0 || strcasecmp(ext, "docx") == 0 || strcasecmp(ext, "csv") == 0 ||
        strcasecmp(ext, "json") == 0 || strcasecmp(ext, "xml") == 0 || strcasecmp(ext, "log") == 0 ||
        strcasecmp(ext, "rtf") == 0 || strcasecmp(ext, "xls") == 0 || strcasecmp(ext, "xlsx") == 0 ||
        strcasecmp(ext, "ppt") == 0 || strcasecmp(ext, "pptx") == 0) return "docs";
    if (strcasecmp(ext, "c") == 0 || strcasecmp(ext, "h") == 0 || strcasecmp(ext, "cpp") == 0 ||
        strcasecmp(ext, "hpp") == 0 || strcasecmp(ext, "py") == 0 || strcasecmp(ext, "js") == 0 ||
        strcasecmp(ext, "mjs") == 0 || strcasecmp(ext, "ts") == 0 || strcasecmp(ext, "html") == 0 ||
        strcasecmp(ext, "htm") == 0 || strcasecmp(ext, "css") == 0 || strcasecmp(ext, "sh") == 0 ||
        strcasecmp(ext, "sql") == 0 || strcasecmp(ext, "java") == 0 || strcasecmp(ext, "rs") == 0 ||
        strcasecmp(ext, "go") == 0 || strcasecmp(ext, "yaml") == 0 || strcasecmp(ext, "yml") == 0 ||
        strcasecmp(ext, "toml") == 0) return "code";
    if (strcasecmp(ext, "png") == 0 || strcasecmp(ext, "jpg") == 0 || strcasecmp(ext, "jpeg") == 0 ||
        strcasecmp(ext, "gif") == 0 || strcasecmp(ext, "svg") == 0 || strcasecmp(ext, "webp") == 0 ||
        strcasecmp(ext, "bmp") == 0 || strcasecmp(ext, "mp4") == 0 || strcasecmp(ext, "m4v") == 0 ||
        strcasecmp(ext, "webm") == 0 || strcasecmp(ext, "mov") == 0 || strcasecmp(ext, "mp3") == 0 ||
        strcasecmp(ext, "wav") == 0 || strcasecmp(ext, "ogg") == 0 || strcasecmp(ext, "m4a") == 0 ||
        strcasecmp(ext, "flac") == 0 || strcasecmp(ext, "zip") == 0 || strcasecmp(ext, "tar") == 0 ||
        strcasecmp(ext, "gz") == 0 || strcasecmp(ext, "rar") == 0 || strcasecmp(ext, "7z") == 0) return "media";
    return "other";
}

void scan_vault_recursive(const char *dir_path, VaultStats *stats) {
    DIR *dir = opendir(dir_path);
    if (!dir) return;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.') continue;
        char child[PATH_MAX];
        if (!join_path(child, sizeof(child), dir_path, entry->d_name)) continue;
        struct stat info;
        int is_sym = 0;
        if (get_path_stat(child, &info, &is_sym) != 0 || is_sym) continue;
        if (S_ISDIR(info.st_mode)) {
            stats->folder_count++;
            scan_vault_recursive(child, stats);
        } else if (S_ISREG(info.st_mode)) {
            long long fsz = (long long)info.st_size;
            stats->file_count++;
            stats->total_bytes += fsz;
            const char *cat = classify_file_extension(entry->d_name);
            if (strcmp(cat, "docs") == 0) { stats->docs_count++; stats->docs_bytes += fsz; }
            else if (strcmp(cat, "code") == 0) { stats->code_count++; stats->code_bytes += fsz; }
            else if (strcmp(cat, "media") == 0) { stats->media_count++; stats->media_bytes += fsz; }
            else { stats->other_count++; stats->other_bytes += fsz; }
        }
    }
    closedir(dir);
}

void emit_recursive_files_json(StreamWriter *out, const char *base_dir,
                               const char *rel_prefix, int *first) {
    DIR *dir = opendir(base_dir);
    if (!dir) return;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.') continue;
        char full_path[PATH_MAX];
        if (!join_path(full_path, sizeof(full_path), base_dir, entry->d_name)) continue;
        struct stat info;
        int is_sym = 0;
        if (get_path_stat(full_path, &info, &is_sym) != 0 || is_sym) continue;

        if (S_ISDIR(info.st_mode)) {
            char next_rel[PATH_MAX];
            if (rel_prefix[0] == '\0') snprintf(next_rel, sizeof(next_rel), "%s", entry->d_name);
            else if (!join_path(next_rel, sizeof(next_rel), rel_prefix, entry->d_name)) continue;

            char modified[40];
            format_ist_time(info.st_mtime, modified, sizeof(modified), 0);
            long long dir_bytes = calc_dir_bytes(full_path);

            if (!(*first)) write_str(out, ",");
            *first = 0;

            write_str(out, "{\"name\":");
            json_string(out, entry->d_name);
            write_str(out, ",\"folderPath\":");
            json_string(out, rel_prefix);
            write_str(out, ",\"relativePath\":");
            json_string(out, next_rel);
            write_str(out, ",\"category\":\"folder\"");
            char meta[160];
            snprintf(meta, sizeof(meta),
                     ",\"type\":\"folder\",\"size\":%lld,\"modifiedEpoch\":%lld,\"modified\":",
                     dir_bytes, (long long)info.st_mtime);
            write_str(out, meta);
            json_string(out, modified);
            write_str(out, "}");

            emit_recursive_files_json(out, full_path, next_rel, first);
        } else if (S_ISREG(info.st_mode)) {
            char modified[40];
            format_ist_time(info.st_mtime, modified, sizeof(modified), 0);
            if (!(*first)) write_str(out, ",");
            *first = 0;
            write_str(out, "{\"name\":");
            json_string(out, entry->d_name);
            write_str(out, ",\"folderPath\":");
            json_string(out, rel_prefix);
            write_str(out, ",\"category\":");
            json_string(out, classify_file_extension(entry->d_name));
            char meta[160];
            snprintf(meta, sizeof(meta),
                     ",\"type\":\"file\",\"size\":%lld,\"modifiedEpoch\":%lld,\"modified\":",
                     (long long)info.st_size, (long long)info.st_mtime);
            write_str(out, meta);
            json_string(out, modified);
            write_str(out, "}");
        }
    }
    closedir(dir);
}

void list_files(StreamWriter *out, const char *target_user, const char *subpath, int recursive_files) {
    char user_root[PATH_MAX];
    VaultStats vstats;
    memset(&vstats, 0, sizeof(vstats));
    if (resolve_user_dir(target_user, user_root, sizeof(user_root), "")) scan_vault_recursive(user_root, &vstats);

    char stats_buf[512];
    snprintf(stats_buf, sizeof(stats_buf),
             ",\"vaultTotalBytes\":%lld,\"vaultStats\":{\"files\":%lld,\"folders\":%lld,"
             "\"docs\":%lld,\"code\":%lld,\"media\":%lld,\"other\":%lld,"
             "\"docsBytes\":%lld,\"codeBytes\":%lld,\"mediaBytes\":%lld,\"otherBytes\":%lld},\"items\":[",
             vstats.total_bytes, vstats.file_count, vstats.folder_count,
             vstats.docs_count, vstats.code_count, vstats.media_count, vstats.other_count,
             vstats.docs_bytes, vstats.code_bytes, vstats.media_bytes, vstats.other_bytes);

    if (recursive_files) {
        write_str(out, "{\"path\":\"\"");
        write_str(out, stats_buf);
        int first = 1;
        emit_recursive_files_json(out, user_root, "", &first);
        write_str(out, "]}");
        return;
    }

    char target_dir[PATH_MAX];
    if (!resolve_user_dir(target_user, target_dir, sizeof(target_dir), subpath)) {
        error_response(out, "Invalid directory path");
        return;
    }

    DIR *dir = opendir(target_dir);
    if (!dir) { error_response(out, "Unable to open directory"); return; }

    write_str(out, "{\"path\":");
    json_string(out, subpath ? subpath : "");
    write_str(out, stats_buf);

    int first = 1;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.') continue;
        char full_path[PATH_MAX];
        if (!join_path(full_path, sizeof(full_path), target_dir, entry->d_name)) continue;
        struct stat info;
        int is_symlink = 0;
        if (get_path_stat(full_path, &info, &is_symlink) != 0 || is_symlink) continue;
        int is_folder = S_ISDIR(info.st_mode);
        if (!is_folder && !S_ISREG(info.st_mode)) continue;

        long long item_bytes = is_folder ? calc_dir_bytes(full_path) : (long long)info.st_size;
        char modified[40];
        format_ist_time(info.st_mtime, modified, sizeof(modified), 0);

        if (!first) write_str(out, ",");
        first = 0;
        write_str(out, "{\"name\":");
        json_string(out, entry->d_name);
        write_str(out, ",\"folderPath\":");
        json_string(out, subpath ? subpath : "");
        write_str(out, ",\"category\":");
        json_string(out, is_folder ? "folder" : classify_file_extension(entry->d_name));
        char meta[160];
        snprintf(meta, sizeof(meta),
                 ",\"type\":\"%s\",\"size\":%lld,\"modifiedEpoch\":%lld,\"modified\":",
                 is_folder ? "folder" : "file", item_bytes, (long long)info.st_mtime);
        write_str(out, meta);
        json_string(out, modified);
        write_str(out, "}");
    }
    closedir(dir);
    write_str(out, "]}");
}

void create_folder(StreamWriter *out, const char *target_user, const char *subpath, const char *name) {
    if (!valid_name(name)) { error_response(out, "Invalid folder name"); return; }
    ensure_user_vault(target_user);
    char target_dir[PATH_MAX];
    if (!resolve_user_dir(target_user, target_dir, sizeof(target_dir), subpath)) {
        error_response(out, "Invalid parent directory");
        return;
    }
    char path[PATH_MAX];
    if (!join_path(path, sizeof(path), target_dir, name)) { error_response(out, "Folder path too long"); return; }
    if (make_dir(path) != 0) { error_response(out, "Unable to create folder. It may already exist."); return; }
    write_str(out, "{\"success\":true,\"message\":\"Folder created\"}");
}

void create_text_file(StreamWriter *out, const char *target_user, const char *subpath, const char *name, const char *content) {
    if (!valid_name(name)) { error_response(out, "Invalid file name"); return; }
    ensure_user_vault(target_user);
    char target_dir[PATH_MAX];
    if (!resolve_user_dir(target_user, target_dir, sizeof(target_dir), subpath)) { error_response(out, "Invalid directory"); return; }
    char path[PATH_MAX];
    if (!join_path(path, sizeof(path), target_dir, name)) { error_response(out, "File path too long"); return; }
    struct stat info;
    if (get_path_stat(path, &info, NULL) == 0) { error_response(out, "A file or folder with that name already exists"); return; }
    size_t len = content ? strlen(content) : 0;
    if ((long long)len >= MAX_UPLOAD) { error_response(out, "File must be less than 100 MB"); return; }
    FILE *fp = fopen(path, "wb");
    if (!fp) { error_response(out, "Unable to write file"); return; }
    if (len > 0) fwrite(content, 1, len, fp);
    fflush(fp); fclose(fp);
    write_str(out, "{\"success\":true,\"message\":\"File saved\"}");
}

void save_text_file(StreamWriter *out, const char *target_user, const char *subpath, const char *name, const char *content) {
    if (!valid_name(name)) { error_response(out, "Invalid file name"); return; }
    ensure_user_vault(target_user);
    char user_root[PATH_MAX];
    VaultStats vstats;
    memset(&vstats, 0, sizeof(vstats));
    if (resolve_user_dir(target_user, user_root, sizeof(user_root), "")) scan_vault_recursive(user_root, &vstats);
    char target_dir[PATH_MAX];
    if (!resolve_user_dir(target_user, target_dir, sizeof(target_dir), subpath)) { error_response(out, "Invalid directory"); return; }
    char path[PATH_MAX];
    if (!join_path(path, sizeof(path), target_dir, name)) { error_response(out, "File path too long"); return; }
    struct stat info;
    if (get_path_stat(path, &info, NULL) != 0 || !S_ISREG(info.st_mode)) { error_response(out, "File not found"); return; }
    size_t len = content ? strlen(content) : 0;
    if ((long long)len >= MAX_UPLOAD) { error_response(out, "File must be less than 100 MB"); return; }
    if ((vstats.total_bytes - (long long)info.st_size + (long long)len) > MAX_STORAGE) {
        error_response(out, "Storage quota exceeded (1 GB total limit)");
        return;
    }
    FILE *fp = fopen(path, "wb");
    if (!fp) { error_response(out, "Unable to save file"); return; }
    if (len > 0 && fwrite(content, 1, len, fp) != len) { fclose(fp); error_response(out, "Disk write error while saving file"); return; }
    fflush(fp); fclose(fp);
    write_str(out, "{\"success\":true,\"message\":\"File saved\"}");
}

void read_text_file(StreamWriter *out, const char *target_user, const char *subpath, const char *name) {
    if (!valid_name(name)) { error_response(out, "Invalid file name"); return; }
    char target_dir[PATH_MAX];
    if (!resolve_user_dir(target_user, target_dir, sizeof(target_dir), subpath)) { error_response(out, "Invalid directory"); return; }
    char path[PATH_MAX];
    if (!join_path(path, sizeof(path), target_dir, name)) { error_response(out, "Invalid path"); return; }
    struct stat info;
    if (get_path_stat(path, &info, NULL) != 0 || !S_ISREG(info.st_mode)) { error_response(out, "File not found"); return; }
    if ((long long)info.st_size > MAX_PREVIEW_READ) { error_response(out, "File exceeds 10 MB inline preview limit."); return; }
    FILE *fp = fopen(path, "rb");
    if (!fp) { error_response(out, "Unable to open file"); return; }
    size_t sz = (size_t)info.st_size;
    char *buf = (char *)malloc(sz + 1);
    if (!buf) { fclose(fp); error_response(out, "Memory allocation error"); return; }
    size_t n = fread(buf, 1, sz, fp);
    buf[n] = '\0';
    fclose(fp);
    if (memchr(buf, '\0', n) != NULL) { free(buf); error_response(out, "Binary file cannot be opened as text."); return; }
    write_str(out, "{\"success\":true,\"name\":");
    json_string(out, name);
    char size_field[64];
    snprintf(size_field, sizeof(size_field), ",\"size\":%lld,\"readOnly\":false,\"content\":", (long long)info.st_size);
    write_str(out, size_field);
    json_string(out, buf);
    write_str(out, "}");
    free(buf);
}

int delete_recursive(const char *path) {
    struct stat info;
    int is_symlink = 0;
    if (get_path_stat(path, &info, &is_symlink) != 0) return -1;
    if (is_symlink || S_ISREG(info.st_mode)) return remove_file(path);
    if (S_ISDIR(info.st_mode)) {
        DIR *dir = opendir(path);
        if (!dir) return -1;
        struct dirent *entry;
        while ((entry = readdir(dir)) != NULL) {
            if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
            char child[PATH_MAX];
            if (!join_path(child, sizeof(child), path, entry->d_name) || delete_recursive(child) != 0) {
                closedir(dir);
                return -1;
            }
        }
        closedir(dir);
        return remove_dir(path);
    }
    return -1;
}

void delete_item(StreamWriter *out, const char *target_user, const char *subpath, const char *name) {
    if (!valid_name(name)) { error_response(out, "Invalid item name"); return; }
    char target_dir[PATH_MAX];
    if (!resolve_user_dir(target_user, target_dir, sizeof(target_dir), subpath)) { error_response(out, "Invalid directory path"); return; }
    char path[PATH_MAX];
    if (!join_path(path, sizeof(path), target_dir, name)) { error_response(out, "Invalid path"); return; }
    struct stat info;
    int is_symlink = 0;
    if (get_path_stat(path, &info, &is_symlink) != 0 || is_symlink) { error_response(out, "Item not found"); return; }
    if (delete_recursive(path) != 0) { error_response(out, "Unable to delete item"); return; }
    write_str(out, "{\"success\":true,\"message\":\"Item deleted\"}");
}

void rename_item(StreamWriter *out, const char *target_user, const char *subpath, const char *old_name, const char *new_name) {
    if (!valid_name(old_name) || !valid_name(new_name)) { error_response(out, "Invalid file or folder name"); return; }
    char target_dir[PATH_MAX];
    if (!resolve_user_dir(target_user, target_dir, sizeof(target_dir), subpath)) { error_response(out, "Invalid directory path"); return; }
    char old_path[PATH_MAX], new_path[PATH_MAX];
    if (!join_path(old_path, sizeof(old_path), target_dir, old_name) || !join_path(new_path, sizeof(new_path), target_dir, new_name)) {
        error_response(out, "Path too long");
        return;
    }
    struct stat info;
    if (get_path_stat(old_path, &info, NULL) != 0) { error_response(out, "Original item not found"); return; }
    if (get_path_stat(new_path, &info, NULL) == 0) { error_response(out, "An item with that name already exists"); return; }
    if (rename(old_path, new_path) != 0) { error_response(out, "Unable to rename item"); return; }
    write_str(out, "{\"success\":true,\"message\":\"Renamed successfully\"}");
}

static void drain_body(StreamReader *in, long long content_length) {
    if (content_length <= 0) return;
    unsigned char buf[CHUNK_SIZE];
    long long rem = content_length;
    while (rem > 0) {
        size_t want = (rem > (long long)CHUNK_SIZE) ? CHUNK_SIZE : (size_t)rem;
        size_t n = reader_read(in, buf, want);
        if (n == 0) break;
        rem -= (long long)n;
    }
}

void upload_file(StreamWriter *out, StreamReader *in, const char *target_user,
                 const char *subpath, const char *filename, long long content_length) {
    if (!valid_name(filename)) { drain_body(in, content_length); response_header(out); error_response(out, "Invalid filename"); return; }
    if (content_length >= MAX_UPLOAD) { drain_body(in, content_length); response_header(out); error_response(out, "File size must be less than 100 MB"); return; }
    ensure_user_vault(target_user);

    char user_root[PATH_MAX];
    VaultStats vstats;
    memset(&vstats, 0, sizeof(vstats));
    if (resolve_user_dir(target_user, user_root, sizeof(user_root), "")) scan_vault_recursive(user_root, &vstats);

    char target_dir[PATH_MAX];
    if (!resolve_user_dir(target_user, target_dir, sizeof(target_dir), subpath)) {
        drain_body(in, content_length); response_header(out); error_response(out, "Invalid target folder"); return;
    }
    char filepath[PATH_MAX];
    if (!join_path(filepath, sizeof(filepath), target_dir, filename)) {
        drain_body(in, content_length); response_header(out); error_response(out, "File path too long"); return;
    }

    long long existing_size = 0;
    struct stat existing_info;
    if (get_path_stat(filepath, &existing_info, NULL) == 0 && S_ISREG(existing_info.st_mode)) existing_size = (long long)existing_info.st_size;

    if (content_length > 0 && (vstats.total_bytes - existing_size + content_length) > MAX_STORAGE) {
        drain_body(in, content_length); response_header(out); error_response(out, "Storage quota exceeded (1 GB total limit)"); return;
    }

    FILE *fp = fopen(filepath, "wb");
    if (!fp) { drain_body(in, content_length); response_header(out); error_response(out, "Unable to save file on server"); return; }

    unsigned char *buffer = (unsigned char *)malloc(CHUNK_SIZE);
    if (!buffer) { fclose(fp); remove_file(filepath); drain_body(in, content_length); response_header(out); error_response(out, "Memory allocation error"); return; }

    long long written = 0;
    int known_length = (content_length > 0);
    while (!known_length || written < content_length) {
        size_t to_read = CHUNK_SIZE;
        if (known_length) {
            long long rem = content_length - written;
            to_read = (rem > (long long)CHUNK_SIZE) ? CHUNK_SIZE : (size_t)rem;
        }
        size_t n = reader_read(in, buffer, to_read);
        if (n == 0) break;
        if ((written + (long long)n) >= MAX_UPLOAD || fwrite(buffer, 1, n, fp) != n) {
            free(buffer); fclose(fp); remove_file(filepath);
            if (known_length) drain_body(in, content_length - written - (long long)n);
            response_header(out); error_response(out, "Upload failed"); return;
        }
        written += (long long)n;
    }
    free(buffer); fflush(fp); fclose(fp);
    response_header(out);
    if (known_length && written != content_length) { remove_file(filepath); error_response(out, "Incomplete file upload"); return; }
    write_str(out, "{\"success\":true,\"message\":\"File uploaded\"}");
}

int parse_byte_range(const char *range_header, long long file_size, long long *out_start, long long *out_end) {
    if (!range_header || file_size <= 0) return 0;
    const char *p = range_header;
    while (*p == ' ' || *p == '\t') p++;
    if (strncasecmp(p, "bytes=", 6) != 0) return 0;
    p += 6;
    const char *dash = strchr(p, '-');
    if (!dash) return -1;
    long long start = 0, end = file_size - 1;
    if (dash == p) {
        char *ep = NULL;
        long long suffix = strtoll(dash + 1, &ep, 10);
        if (ep == dash + 1 || suffix <= 0) return -1;
        if (suffix > file_size) suffix = file_size;
        start = file_size - suffix;
    } else {
        char *ep = NULL;
        start = strtoll(p, &ep, 10);
        if (ep != dash || start < 0 || start >= file_size) return -1;
        if (isdigit((unsigned char)dash[1])) {
            end = strtoll(dash + 1, &ep, 10);
            if (end < start) return -1;
            if (end >= file_size) end = file_size - 1;
        }
    }
    *out_start = start; *out_end = end;
    return 1;
}

void preview_file(StreamWriter *out, const char *target_user, const char *subpath,
                  const char *filename, int as_text, const char *range_header) {
    if (!valid_name(filename)) { response_header(out); error_response(out, "Invalid filename"); return; }
    char target_dir[PATH_MAX];
    if (!resolve_user_dir(target_user, target_dir, sizeof(target_dir), subpath)) { response_header(out); error_response(out, "Invalid directory"); return; }
    char filepath[PATH_MAX];
    if (!join_path(filepath, sizeof(filepath), target_dir, filename)) { response_header(out); error_response(out, "Invalid path"); return; }
    struct stat info;
    if (get_path_stat(filepath, &info, NULL) != 0 || !S_ISREG(info.st_mode)) { response_header(out); error_response(out, "File not found"); return; }
    long long file_size = (long long)info.st_size;
    if (file_size >= MAX_UPLOAD) { response_header(out); error_response(out, "File must be less than 100 MB to preview."); return; }

    long long start = 0, end = (file_size > 0) ? (file_size - 1) : 0;
    int range_rc = parse_byte_range(range_header, file_size, &start, &end);
    if (range_rc < 0) {
        send_status_if_standalone(out, "416 Range Not Satisfiable");
        char hdr[128];
        snprintf(hdr, sizeof(hdr), "Content-Range: bytes */%lld\r\nContent-Length: 0\r\n\r\n", file_size);
        write_str(out, hdr);
        return;
    }

    FILE *fp = fopen(filepath, "rb");
    if (!fp) { response_header(out); error_response(out, "Unable to read file"); return; }
    if (range_rc == 1 && start > 0 && seek_file_64(fp, start) != 0) { fclose(fp); response_header(out); error_response(out, "Unable to seek file"); return; }

    long long content_len = (file_size == 0) ? 0 : (end - start + 1);
    const char *mime = as_text ? "text/plain; charset=utf-8" : get_mime_type(filename);
    char hdr[1024];
    if (range_rc == 1 && file_size > 0) {
        send_status_if_standalone(out, "206 Partial Content");
        snprintf(hdr, sizeof(hdr),
                 "Content-Type: %s\r\nContent-Disposition: inline; filename=\"%.255s\"\r\n"
                 "Accept-Ranges: bytes\r\nContent-Range: bytes %lld-%lld/%lld\r\n"
                 "Content-Length: %lld\r\nX-Content-Type-Options: nosniff\r\nCache-Control: no-store\r\n\r\n",
                 mime, filename, start, end, file_size, content_len);
    } else {
        send_status_if_standalone(out, "200 OK");
        snprintf(hdr, sizeof(hdr),
                 "Content-Type: %s\r\nContent-Disposition: inline; filename=\"%.255s\"\r\n"
                 "Accept-Ranges: bytes\r\nContent-Length: %lld\r\nX-Content-Type-Options: nosniff\r\nCache-Control: no-store\r\n\r\n",
                 mime, filename, content_len);
    }
    if (!write_str(out, hdr)) { fclose(fp); return; }

    unsigned char *buffer = (unsigned char *)malloc(CHUNK_SIZE);
    if (!buffer) { fclose(fp); return; }
    long long remaining = content_len;
    while (remaining > 0) {
        size_t want = (remaining > CHUNK_SIZE) ? CHUNK_SIZE : (size_t)remaining;
        size_t n = fread(buffer, 1, want, fp);
        if (n == 0 || !write_all(out, buffer, n)) break;
        remaining -= (long long)n;
    }
    free(buffer); fclose(fp);
}

void download_file(StreamWriter *out, const char *target_user, const char *subpath, const char *filename) {
    if (!valid_name(filename)) { response_header(out); error_response(out, "Invalid filename"); return; }
    char target_dir[PATH_MAX];
    if (!resolve_user_dir(target_user, target_dir, sizeof(target_dir), subpath)) { response_header(out); error_response(out, "Invalid directory"); return; }
    char filepath[PATH_MAX];
    if (!join_path(filepath, sizeof(filepath), target_dir, filename)) { response_header(out); error_response(out, "Invalid path"); return; }
    struct stat info;
    if (get_path_stat(filepath, &info, NULL) != 0 || !S_ISREG(info.st_mode)) { response_header(out); error_response(out, "File not found"); return; }
    FILE *fp = fopen(filepath, "rb");
    if (!fp) { response_header(out); error_response(out, "Unable to read file"); return; }
    send_status_if_standalone(out, "200 OK");
    char hdr[1024];
    snprintf(hdr, sizeof(hdr),
             "Content-Type: application/octet-stream\r\nContent-Disposition: attachment; filename=\"%.255s\"\r\n"
             "Content-Length: %lld\r\nCache-Control: no-store\r\n\r\n", filename, (long long)info.st_size);
    if (!write_str(out, hdr)) { fclose(fp); return; }
    unsigned char *buffer = (unsigned char *)malloc(CHUNK_SIZE);
    if (!buffer) { fclose(fp); return; }
    size_t n;
    while ((n = fread(buffer, 1, CHUNK_SIZE, fp)) > 0) if (!write_all(out, buffer, n)) break;
    free(buffer); fclose(fp);
}

void send_auth_success(StreamWriter *out, const char *token, const UserRecord *rec) {
    write_str(out, "{\"success\":true,\"token\":");
    json_string(out, token);
    write_str(out, ",\"user\":{\"username\":");
    json_string(out, rec->username);
    write_str(out, ",\"displayName\":");
    json_string(out, rec->display_name);
    write_str(out, ",\"bio\":");
    json_string(out, rec->bio);
    write_str(out, ",\"createdAt\":");
    json_string(out, rec->created_at);
    write_str(out, ",\"lastLogin\":");
    json_string(out, rec->last_login);
    write_str(out, ",\"role\":\"user\"}}");
}

void handle_api_request(const char *method, const char *query, const char *auth_header,
                        const char *range_header, long long content_length,
                        StreamReader *in, StreamWriter *out) {
    char action[64] = "", subpath[1024] = "", filename[512] = "", token[128] = "";
    char recursive_param[16] = "", as_text_param[16] = "", size_param[32] = "";

    get_parameter(query, "action", action, sizeof(action));
    get_parameter(query, "path", subpath, sizeof(subpath));
    get_parameter(query, "filename", filename, sizeof(filename));
    get_parameter(query, "token", token, sizeof(token));
    get_parameter(query, "recursive", recursive_param, sizeof(recursive_param));
    get_parameter(query, "asText", as_text_param, sizeof(as_text_param));
    get_parameter(query, "size", size_param, sizeof(size_param));

    if (content_length <= 0 && size_param[0] != '\0') content_length = strtoll(size_param, NULL, 10);

    if (token[0] == '\0' && auth_header) {
        const char *ap = auth_header;
        while (*ap == ' ' || *ap == '\t') ap++;
        if (strncasecmp(ap, "Bearer ", 7) == 0) {
            ap += 7;
            while (*ap == ' ' || *ap == '\t') ap++;
            snprintf(token, sizeof(token), "%s", ap);
            size_t tlen = strlen(token);
            while (tlen > 0 && (token[tlen - 1] == '\r' || token[tlen - 1] == '\n' ||
                                token[tlen - 1] == ' ' || token[tlen - 1] == '\t')) token[--tlen] = '\0';
        }
    }

    if (strcmp(action, "preview") == 0) {
        char username[64] = "";
        if (!validate_session_token(token, username, sizeof(username))) { response_header(out); error_response(out, "Unauthorized. Please sign in."); return; }
        preview_file(out, username, subpath, filename, strcmp(as_text_param, "1") == 0, range_header);
        return;
    }
    if (strcmp(action, "download") == 0) {
        char username[64] = "";
        if (!validate_session_token(token, username, sizeof(username))) { response_header(out); error_response(out, "Unauthorized. Please sign in."); return; }
        download_file(out, username, subpath, filename);
        return;
    }
    if (strcmp(action, "upload") == 0) {
        char username[64] = "";
        if (!validate_session_token(token, username, sizeof(username))) { drain_body(in, content_length); response_header(out); error_response(out, "Unauthorized. Please sign in."); return; }
        if (!method || strcasecmp(method, "POST") != 0) { drain_body(in, content_length); response_header(out); error_response(out, "POST method required"); return; }
        upload_file(out, in, username, subpath, filename, content_length);
        return;
    }

    char *body = NULL;
    if (method && strcasecmp(method, "POST") == 0 && content_length > 0) {
        if (content_length >= MAX_INPUT) { response_header(out); error_response(out, "Request payload too large"); return; }
        body = (char *)malloc((size_t)content_length + 1);
        if (!body) { response_header(out); error_response(out, "Out of memory"); return; }
        size_t received = reader_read(in, body, (size_t)content_length);
        body[received] = '\0';
    }

    if (token[0] == '\0' && body) get_parameter(body, "token", token, sizeof(token));
    if (subpath[0] == '\0' && body) get_parameter(body, "path", subpath, sizeof(subpath));
    response_header(out);

    if (strcmp(action, "login") == 0) {
        char raw_user[64] = "", username[64] = "", password[128] = "";
        get_parameter(body, "username", raw_user, sizeof(raw_user));
        get_parameter(body, "password", password, sizeof(password));
        free(body);
        UserRecord rec;
        if (!normalize_username(raw_user, username, sizeof(username)) || !find_user_record(username, &rec)) { error_response(out, "Invalid username or password"); return; }
        char computed_hash[65] = "";
        hash_password_hex(rec.salt, password, computed_hash);
        if (strcmp(rec.hash, computed_hash) != 0) { error_response(out, "Invalid username or password"); return; }
        char now_ts[40]; current_timestamp(now_ts, sizeof(now_ts));
        modify_or_delete_user_record(username, 0, NULL, NULL, now_ts, NULL, NULL);
        snprintf(rec.last_login, sizeof(rec.last_login), "%s", now_ts);
        ensure_user_vault(username);
        char new_token[65]; create_session_token(username, new_token);
        send_auth_success(out, new_token, &rec);
        return;
    }

    if (strcmp(action, "register") == 0) {
        char raw_user[64] = "", username[64] = "", display_name[64] = "", bio[256] = "", password[128] = "";
        get_parameter(body, "username", raw_user, sizeof(raw_user));
        get_parameter(body, "displayName", display_name, sizeof(display_name));
        get_parameter(body, "bio", bio, sizeof(bio));
        get_parameter(body, "password", password, sizeof(password));
        free(body);
        if (!normalize_username(raw_user, username, sizeof(username))) { error_response(out, "Username must be 3-32 characters"); return; }
        if (strlen(password) < 6 || strlen(password) > 100) { error_response(out, "Password must be at least 6 characters"); return; }
        int rc = create_user_account(username, display_name, bio, password);
        if (rc != 0) { error_response(out, rc == -1 ? "Username already taken" : "Unable to create account"); return; }
        UserRecord rec; find_user_record(username, &rec);
        char new_token[65]; create_session_token(username, new_token);
        send_auth_success(out, new_token, &rec);
        return;
    }

    if (strcmp(action, "logout") == 0) { destroy_session_token(token); write_str(out, "{\"success\":true}"); free(body); return; }

    char username[64] = "";
    if (!validate_session_token(token, username, sizeof(username))) { error_response(out, "Session expired. Please sign in again."); free(body); return; }

    if (strcmp(action, "me") == 0) {
        UserRecord rec;
        if (!find_user_record(username, &rec)) error_response(out, "User account not found");
        else { ensure_user_vault(username); send_auth_success(out, token, &rec); }
        free(body); return;
    }

    if (strcmp(action, "update_profile") == 0) {
        char new_dn[64] = "", new_bio[256] = "";
        if (body) { get_parameter(body, "displayName", new_dn, sizeof(new_dn)); get_parameter(body, "bio", new_bio, sizeof(new_bio)); }
        modify_or_delete_user_record(username, 0, new_dn, new_bio, NULL, NULL, NULL);
        UserRecord rec; find_user_record(username, &rec);
        send_auth_success(out, token, &rec);
        free(body); return;
    }

    if (strcmp(action, "change_password") == 0) {
        char current_pw[128] = "", new_pw[128] = "";
        if (body) { get_parameter(body, "currentPassword", current_pw, sizeof(current_pw)); get_parameter(body, "newPassword", new_pw, sizeof(new_pw)); }
        free(body);
        UserRecord rec;
        if (!find_user_record(username, &rec)) { error_response(out, "Account not found."); return; }
        char computed[65] = ""; hash_password_hex(rec.salt, current_pw, computed);
        if (strcmp(rec.hash, computed) != 0) { error_response(out, "Current password is incorrect."); return; }
        char new_salt[33], new_hash[65];
        generate_random_hex(new_salt, 16); hash_password_hex(new_salt, new_pw, new_hash);
        modify_or_delete_user_record(username, 0, NULL, NULL, NULL, new_salt, new_hash);
        write_str(out, "{\"success\":true}"); return;
    }

    if (strcmp(action, "delete_account") == 0) {
        char password[128] = "";
        if (body) get_parameter(body, "password", password, sizeof(password));
        free(body);
        UserRecord rec;
        if (!find_user_record(username, &rec)) { error_response(out, "Account not found"); return; }
        char computed_hash[65] = ""; hash_password_hex(rec.salt, password, computed_hash);
        if (strcmp(rec.hash, computed_hash) != 0) { error_response(out, "Incorrect password."); return; }
        char vault_path[PATH_MAX];
        if (resolve_user_dir(username, vault_path, sizeof(vault_path), "")) delete_recursive(vault_path);
        destroy_all_user_sessions(username);
        modify_or_delete_user_record(username, 1, NULL, NULL, NULL, NULL, NULL);
        write_str(out, "{\"success\":true}"); return;
    }

    if (strcmp(action, "list") == 0) {
        ensure_user_vault(username);
        list_files(out, username, subpath, strcmp(recursive_param, "1") == 0);
        free(body); return;
    }

    char name[512] = "", new_name[512] = "";
    if (body) { get_parameter(body, "name", name, sizeof(name)); get_parameter(body, "newName", new_name, sizeof(new_name)); }

    if (strcmp(action, "create") == 0) create_folder(out, username, subpath, name);
    else if (strcmp(action, "create_file") == 0) {
        char *content = (char *)malloc(MAX_INPUT);
        if (content) { get_parameter(body, "content", content, MAX_INPUT); create_text_file(out, username, subpath, name, content); free(content); }
        else error_response(out, "Out of memory");
    } else if (strcmp(action, "read") == 0) read_text_file(out, username, subpath, name);
    else if (strcmp(action, "save") == 0) {
        char *content = (char *)malloc(MAX_INPUT);
        if (content) { get_parameter(body, "content", content, MAX_INPUT); save_text_file(out, username, subpath, name, content); free(content); }
        else error_response(out, "Out of memory");
    } else if (strcmp(action, "delete") == 0) delete_item(out, username, subpath, name);
    else if (strcmp(action, "rename") == 0) rename_item(out, username, subpath, name, new_name);
    else error_response(out, "Unknown action");
    free(body);
}

void serve_static_file(StreamWriter *out, const char *req_path) {
    const char *clean = strcmp(req_path, "/") == 0 ? "/index.html" : req_path;
    if (strstr(clean, "..") != NULL || strchr(clean, '\\') != NULL) {
        write_str(out, "HTTP/1.1 403 Forbidden\r\nContent-Length: 9\r\nConnection: close\r\n\r\nForbidden");
        return;
    }
    char filepath[PATH_MAX];
    if (!join_path(filepath, sizeof(filepath), ".", clean + (clean[0] == '/' ? 1 : 0))) {
        write_str(out, "HTTP/1.1 400 Bad Request\r\nContent-Length: 11\r\nConnection: close\r\n\r\nBad Request");
        return;
    }
    struct stat info;
    if (stat(filepath, &info) != 0 || !S_ISREG(info.st_mode)) {
        const char *slash = strrchr(clean, '/');
        const char *leaf = slash ? slash + 1 : clean;
        if (strchr(leaf, '.') == NULL && stat("./index.html", &info) == 0 && S_ISREG(info.st_mode)) snprintf(filepath, sizeof(filepath), "./index.html");
        else { write_str(out, "HTTP/1.1 404 Not Found\r\nContent-Length: 9\r\nConnection: close\r\n\r\nNot Found"); return; }
    }
    FILE *fp = fopen(filepath, "rb");
    if (!fp) { write_str(out, "HTTP/1.1 500 Internal Server Error\r\nContent-Length: 5\r\nConnection: close\r\n\r\nError"); return; }
    char hdr[512];
    snprintf(hdr, sizeof(hdr),
             "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %lld\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n",
             get_mime_type(filepath), (long long)info.st_size);
    if (!write_str(out, hdr)) { fclose(fp); return; }
    unsigned char buffer[STREAM_BUF_SIZE];
    size_t n;
    while ((n = fread(buffer, 1, sizeof(buffer), fp)) > 0) if (!write_all(out, buffer, n)) break;
    fclose(fp);
}

void handle_http_client(socket_t client_fd) {
#ifndef _WIN32
    struct timeval tv = {300, 0};
    setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(client_fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
    StreamReader reader; StreamWriter writer;
    reader_init_fd(&reader, client_fd); writer_init_fd(&writer, client_fd);
    char line[4096];
    if (reader_read_line(&reader, line, sizeof(line)) <= 0) { close_socket(client_fd); return; }
    char method[16] = "", uri[4096] = "";
    if (sscanf(line, "%15s %4095s", method, uri) != 2) { close_socket(client_fd); return; }
    long long content_length = 0;
    char auth_header[256] = "", range_header[128] = "";
    int expect_continue = 0;
    while (reader_read_line(&reader, line, sizeof(line)) > 0) {
        if (strcmp(line, "\r\n") == 0 || strcmp(line, "\n") == 0) break;
        if (strncasecmp(line, "Content-Length:", 15) == 0) content_length = strtoll(line + 15, NULL, 10);
        else if (strncasecmp(line, "Authorization:", 14) == 0) {
            const char *val = line + 14; while (*val == ' ' || *val == '\t') val++;
            snprintf(auth_header, sizeof(auth_header), "%s", val);
            size_t alen = strlen(auth_header);
            while (alen > 0 && (auth_header[alen - 1] == '\r' || auth_header[alen - 1] == '\n')) auth_header[--alen] = '\0';
        } else if (strncasecmp(line, "Range:", 6) == 0) {
            const char *val = line + 6; while (*val == ' ' || *val == '\t') val++;
            snprintf(range_header, sizeof(range_header), "%s", val);
            size_t rlen = strlen(range_header);
            while (rlen > 0 && (range_header[rlen - 1] == '\r' || range_header[rlen - 1] == '\n')) range_header[--rlen] = '\0';
        } else if (strncasecmp(line, "Expect:", 7) == 0 && strstr(line + 7, "100-continue") != NULL) expect_continue = 1;
    }
    if (expect_continue) write_str(&writer, "HTTP/1.1 100 Continue\r\n\r\n");
    char *qmark = strchr(uri, '?');
    const char *query = "";
    if (qmark) { *qmark = '\0'; query = qmark + 1; }
    if (strncmp(uri, "/cgi-bin/filemanager.cgi", 24) == 0)
        handle_api_request(method, query, auth_header, range_header, content_length, &reader, &writer);
    else serve_static_file(&writer, uri);
    close_socket(client_fd);
}

#ifndef _WIN32
static void *client_thread_fn(void *arg) {
    socket_t client_fd = *(socket_t *)arg;
    free(arg);
    handle_http_client(client_fd);
    return NULL;
}
#endif

int run_standalone_server(int port) {
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 1;
#else
    signal(SIGPIPE, SIG_IGN);
#endif
    is_standalone = 1;
    ensure_data_stores(".");
    socket_t server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd == INVALID_SOCK) return 1;
    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof(opt));
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET; addr.sin_addr.s_addr = htonl(INADDR_ANY); addr.sin_port = htons((uint16_t)port);
    if (bind(server_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 || listen(server_fd, 64) < 0) { close_socket(server_fd); return 1; }
    printf("FileVault C server running at http://localhost:%d (IST enabled)\n", port);
    fflush(stdout);
    while (1) {
        socket_t client_fd = accept(server_fd, NULL, NULL);
        if (client_fd == INVALID_SOCK) { if (errno == EINTR) continue; break; }
#ifndef _WIN32
        socket_t *pfd = (socket_t *)malloc(sizeof(socket_t));
        if (pfd) {
            *pfd = client_fd;
            pthread_t tid; pthread_attr_t attr;
            pthread_attr_init(&attr); pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
            if (pthread_create(&tid, &attr, client_thread_fn, pfd) != 0) { free(pfd); handle_http_client(client_fd); }
            pthread_attr_destroy(&attr);
        } else handle_http_client(client_fd);
#else
        handle_http_client(client_fd);
#endif
    }
    close_socket(server_fd);
#ifdef _WIN32
    WSACleanup();
#endif
    return 0;
}

int main(int argc, char *argv[]) {
    const char *method = getenv("REQUEST_METHOD");
    if (!method) {
        int port = 8080;
        const char *env_port = getenv("PORT");
        if (env_port && atoi(env_port) > 0) port = atoi(env_port);
        else if (argc > 1 && atoi(argv[1]) > 0) port = atoi(argv[1]);
        return run_standalone_server(port);
    }
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    const char *root = getenv("DOCUMENT_ROOT");
    if (!root || root[0] == '\0') root = ".";
    ensure_data_stores(root);
    const char *qs = getenv("QUERY_STRING");
    const char *len_str = getenv("CONTENT_LENGTH");
    const char *auth_hdr = getenv("HTTP_AUTHORIZATION");
    const char *range_hdr = getenv("HTTP_RANGE");
    long long content_length = len_str ? strtoll(len_str, NULL, 10) : 0;
    StreamReader reader; StreamWriter writer;
    reader_init_fp(&reader, stdin); writer_init_fp(&writer, stdout);
    handle_api_request(method, qs ? qs : "", auth_hdr ? auth_hdr : "", range_hdr ? range_hdr : "", content_length, &reader, &writer);
    return 0;
}
