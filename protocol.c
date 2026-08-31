#include "protocol.h"

#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

ssize_t send_all(int socket_fd, const void *buffer, size_t length) {
    const char *cursor = buffer;
    size_t sent = 0;

    while (sent < length) {
        ssize_t result = send(socket_fd, cursor + sent, length - sent, 0);
        if (result <= 0) {
            return result;
        }
        sent += (size_t)result;
    }

    return (ssize_t)sent;
}

int recv_all(int socket_fd, void *buffer, size_t length) {
    char *cursor = buffer;
    size_t received_total = 0;

    while (received_total < length) {
        ssize_t received = recv(socket_fd, cursor + received_total, length - received_total, 0);
        if (received <= 0) {
            return 0;
        }
        received_total += (size_t)received;
    }

    return 1;
}

int receive_line(int socket_fd, char *buffer, size_t size) {
    size_t index = 0;

    while (index + 1 < size) {
        char c;
        ssize_t received = recv(socket_fd, &c, 1, 0);
        if (received <= 0) {
            return 0;
        }

        if (c == '\n') {
            break;
        }

        buffer[index++] = c;
    }

    buffer[index] = '\0';
    return 1;
}

int send_line(int socket_fd, const char *line) {
    return send_all(socket_fd, line, strlen(line)) > 0;
}

uint64_t fnv1a_init(void) {
    return HASH_OFFSET;
}

uint64_t fnv1a_update(uint64_t hash, const unsigned char *buffer, size_t length) {
    for (size_t i = 0; i < length; i++) {
        hash ^= (uint64_t)buffer[i];
        hash *= HASH_PRIME;
    }

    return hash;
}

int checksum_file(const char *path, uint64_t *checksum) {
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return 0;
    }

    unsigned char buffer[BUFFER_SIZE];
    uint64_t hash = fnv1a_init();
    size_t read_count;

    while ((read_count = fread(buffer, 1, sizeof(buffer), file)) > 0) {
        hash = fnv1a_update(hash, buffer, read_count);
    }

    if (ferror(file)) {
        fclose(file);
        return 0;
    }

    fclose(file);
    *checksum = hash;
    return 1;
}

int file_size_bytes(const char *path, long long *size) {
    struct stat file_stat;
    if (stat(path, &file_stat) == -1 || !S_ISREG(file_stat.st_mode)) {
        return 0;
    }

    *size = (long long)file_stat.st_size;
    return 1;
}

int valid_filename(const char *filename) {
    size_t length;

    if (filename == NULL || filename[0] == '\0') {
        return 0;
    }

    length = strlen(filename);
    if (length > MAX_FILENAME) {
        return 0;
    }

    if (strcmp(filename, ".") == 0 || strcmp(filename, "..") == 0) {
        return 0;
    }

    if (filename[0] == '.') {
        return 0;
    }

    for (size_t i = 0; i < length; i++) {
        unsigned char c = (unsigned char)filename[i];
        if (!(isalnum(c) || c == '.' || c == '_' || c == '-')) {
            return 0;
        }
    }

    return 1;
}

void extract_basename(const char *path, char *output, size_t output_size) {
    const char *slash = strrchr(path, '/');
    const char *backslash = strrchr(path, '\\');
    const char *base = path;

    if (slash != NULL && slash + 1 > base) {
        base = slash + 1;
    }

    if (backslash != NULL && backslash + 1 > base) {
        base = backslash + 1;
    }

    snprintf(output, output_size, "%s", base);
}

void trim_newline(char *text) {
    text[strcspn(text, "\r\n")] = '\0';
}

int ensure_directory(const char *path) {
    if (mkdir(path, 0755) == -1 && errno != EEXIST) {
        return 0;
    }

    return 1;
}

void format_checksum(uint64_t checksum, char *output, size_t output_size) {
    snprintf(output, output_size, "%016llx", (unsigned long long)checksum);
}

