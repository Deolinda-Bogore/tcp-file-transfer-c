#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stdint.h>
#include <stdio.h>
#include <sys/types.h>

#define BUFFER_SIZE 4096
#define COMMAND_SIZE 512
#define MAX_FILENAME 160
#define STORAGE_DIR "server_files"
#define DOWNLOAD_DIR "client_downloads"
#define LOG_FILE "server.log"

#define HASH_OFFSET 1469598103934665603ULL
#define HASH_PRIME 1099511628211ULL

ssize_t send_all(int socket_fd, const void *buffer, size_t length);
int recv_all(int socket_fd, void *buffer, size_t length);
int receive_line(int socket_fd, char *buffer, size_t size);
int send_line(int socket_fd, const char *line);

uint64_t fnv1a_init(void);
uint64_t fnv1a_update(uint64_t hash, const unsigned char *buffer, size_t length);
int checksum_file(const char *path, uint64_t *checksum);
int file_size_bytes(const char *path, long long *size);

int valid_filename(const char *filename);
void extract_basename(const char *path, char *output, size_t output_size);
void trim_newline(char *text);
int ensure_directory(const char *path);
void format_checksum(uint64_t checksum, char *output, size_t output_size);

#endif

