#include "protocol.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    int client_fd;
    int client_id;
    char address[INET_ADDRSTRLEN];
    int port;
} client_context_t;

static pthread_mutex_t log_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t file_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t stats_mutex = PTHREAD_MUTEX_INITIALIZER;
static int next_client_id = 1;
static int active_clients = 0;
static unsigned long long total_uploads = 0;
static unsigned long long total_downloads = 0;

static void die(const char *message) {
    perror(message);
    exit(EXIT_FAILURE);
}

static void log_event(int client_id, const char *format, ...) {
    FILE *log_file;
    time_t now = time(NULL);
    struct tm local_time;
    char timestamp[32];
    va_list args;

    localtime_r(&now, &local_time);
    strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M:%S", &local_time);

    pthread_mutex_lock(&log_mutex);
    log_file = fopen(LOG_FILE, "a");
    if (log_file != NULL) {
        fprintf(log_file, "[%s] client=%d ", timestamp, client_id);
        va_start(args, format);
        vfprintf(log_file, format, args);
        va_end(args);
        fprintf(log_file, "\n");
        fclose(log_file);
    }
    pthread_mutex_unlock(&log_mutex);
}

static void increment_active_clients(void) {
    pthread_mutex_lock(&stats_mutex);
    active_clients++;
    pthread_mutex_unlock(&stats_mutex);
}

static void decrement_active_clients(void) {
    pthread_mutex_lock(&stats_mutex);
    active_clients--;
    pthread_mutex_unlock(&stats_mutex);
}

static void count_upload(void) {
    pthread_mutex_lock(&stats_mutex);
    total_uploads++;
    pthread_mutex_unlock(&stats_mutex);
}

static void count_download(void) {
    pthread_mutex_lock(&stats_mutex);
    total_downloads++;
    pthread_mutex_unlock(&stats_mutex);
}

static void build_storage_path(char *path, size_t path_size, const char *filename) {
    snprintf(path, path_size, "%s/%s", STORAGE_DIR, filename);
}

static int send_error(int client_fd, const char *message) {
    char response[COMMAND_SIZE];
    snprintf(response, sizeof(response), "ERROR %s\n", message);
    return send_line(client_fd, response);
}

static int parse_checksum(const char *text, uint64_t *checksum) {
    unsigned long long parsed = 0;
    if (sscanf(text, "%llx", &parsed) != 1) {
        return 0;
    }
    *checksum = (uint64_t)parsed;
    return 1;
}

static void handle_list(int client_fd, int client_id) {
    DIR *dir;
    struct dirent *entry;
    int found = 0;

    pthread_mutex_lock(&file_mutex);
    dir = opendir(STORAGE_DIR);
    if (dir == NULL) {
        pthread_mutex_unlock(&file_mutex);
        send_error(client_fd, "Could not open storage directory");
        log_event(client_id, "LIST failed: storage directory unavailable");
        return;
    }

    send_line(client_fd, "OK LIST\n");

    while ((entry = readdir(dir)) != NULL) {
        char path[COMMAND_SIZE];
        long long size = 0;
        uint64_t checksum = 0;
        char checksum_text[32];
        char line[COMMAND_SIZE];

        if (!valid_filename(entry->d_name)) {
            continue;
        }

        build_storage_path(path, sizeof(path), entry->d_name);
        if (!file_size_bytes(path, &size) || !checksum_file(path, &checksum)) {
            continue;
        }

        format_checksum(checksum, checksum_text, sizeof(checksum_text));
        snprintf(line, sizeof(line), "FILE %s %lld %s\n", entry->d_name, size, checksum_text);
        send_line(client_fd, line);
        found = 1;
    }

    closedir(dir);
    pthread_mutex_unlock(&file_mutex);

    if (!found) {
        send_line(client_fd, "EMPTY\n");
    }

    send_line(client_fd, "END\n");
    log_event(client_id, "LIST completed");
}

static void handle_stat(int client_fd, int client_id, const char *filename) {
    char path[COMMAND_SIZE];
    long long size = 0;
    uint64_t checksum = 0;
    char checksum_text[32];
    char response[COMMAND_SIZE];

    if (!valid_filename(filename)) {
        send_error(client_fd, "Invalid filename");
        log_event(client_id, "STAT rejected invalid filename '%s'", filename);
        return;
    }

    pthread_mutex_lock(&file_mutex);
    build_storage_path(path, sizeof(path), filename);
    if (!file_size_bytes(path, &size) || !checksum_file(path, &checksum)) {
        pthread_mutex_unlock(&file_mutex);
        send_error(client_fd, "File not found");
        log_event(client_id, "STAT failed for '%s'", filename);
        return;
    }
    pthread_mutex_unlock(&file_mutex);

    format_checksum(checksum, checksum_text, sizeof(checksum_text));
    snprintf(response, sizeof(response), "OK STAT %s %lld %s\n", filename, size, checksum_text);
    send_line(client_fd, response);
    log_event(client_id, "STAT completed for '%s'", filename);
}

static void handle_delete(int client_fd, int client_id, const char *filename) {
    char path[COMMAND_SIZE];

    if (!valid_filename(filename)) {
        send_error(client_fd, "Invalid filename");
        log_event(client_id, "DELETE rejected invalid filename '%s'", filename);
        return;
    }

    pthread_mutex_lock(&file_mutex);
    build_storage_path(path, sizeof(path), filename);
    if (unlink(path) == -1) {
        pthread_mutex_unlock(&file_mutex);
        send_error(client_fd, "File not found or could not be deleted");
        log_event(client_id, "DELETE failed for '%s'", filename);
        return;
    }
    pthread_mutex_unlock(&file_mutex);

    send_line(client_fd, "OK DELETE complete\n");
    log_event(client_id, "DELETE completed for '%s'", filename);
}

static void handle_upload(
    int client_fd,
    int client_id,
    const char *filename,
    long long file_size,
    uint64_t expected_checksum
) {
    char temp_path[COMMAND_SIZE];
    char final_path[COMMAND_SIZE];
    char buffer[BUFFER_SIZE];
    long long remaining = file_size;
    uint64_t actual_checksum = fnv1a_init();
    FILE *file;

    if (!valid_filename(filename)) {
        send_error(client_fd, "Invalid filename");
        log_event(client_id, "UPLOAD rejected invalid filename '%s'", filename);
        return;
    }

    if (file_size < 0) {
        send_error(client_fd, "Invalid file size");
        log_event(client_id, "UPLOAD rejected invalid size for '%s'", filename);
        return;
    }

    build_storage_path(final_path, sizeof(final_path), filename);
    snprintf(temp_path, sizeof(temp_path), "%s/%s.tmp.%d", STORAGE_DIR, filename, client_id);

    file = fopen(temp_path, "wb");
    if (file == NULL) {
        send_error(client_fd, "Could not create file");
        log_event(client_id, "UPLOAD failed creating temp file for '%s'", filename);
        return;
    }

    send_line(client_fd, "READY\n");

    while (remaining > 0) {
        size_t chunk = remaining < BUFFER_SIZE ? (size_t)remaining : BUFFER_SIZE;
        ssize_t received = recv(client_fd, buffer, chunk, 0);

        if (received <= 0) {
            fclose(file);
            unlink(temp_path);
            log_event(client_id, "UPLOAD interrupted for '%s'", filename);
            return;
        }

        if (fwrite(buffer, 1, (size_t)received, file) != (size_t)received) {
            fclose(file);
            unlink(temp_path);
            send_error(client_fd, "Write failure during upload");
            log_event(client_id, "UPLOAD write failure for '%s'", filename);
            return;
        }

        actual_checksum = fnv1a_update(actual_checksum, (unsigned char *)buffer, (size_t)received);
        remaining -= received;
    }

    if (fclose(file) != 0) {
        unlink(temp_path);
        send_error(client_fd, "Could not finalize uploaded file");
        log_event(client_id, "UPLOAD close failure for '%s'", filename);
        return;
    }

    if (actual_checksum != expected_checksum) {
        char actual_text[32];
        char expected_text[32];
        char response[COMMAND_SIZE];

        unlink(temp_path);
        format_checksum(expected_checksum, expected_text, sizeof(expected_text));
        format_checksum(actual_checksum, actual_text, sizeof(actual_text));
        snprintf(
            response,
            sizeof(response),
            "ERROR Checksum mismatch expected=%s actual=%s\n",
            expected_text,
            actual_text
        );
        send_line(client_fd, response);
        log_event(client_id, "UPLOAD checksum mismatch for '%s'", filename);
        return;
    }

    pthread_mutex_lock(&file_mutex);
    if (rename(temp_path, final_path) == -1) {
        unlink(temp_path);
        pthread_mutex_unlock(&file_mutex);
        send_error(client_fd, "Could not save uploaded file");
        log_event(client_id, "UPLOAD rename failure for '%s'", filename);
        return;
    }
    pthread_mutex_unlock(&file_mutex);

    count_upload();
    send_line(client_fd, "OK UPLOAD complete\n");
    log_event(client_id, "UPLOAD completed for '%s' (%lld bytes)", filename, file_size);
}

static void handle_download(int client_fd, int client_id, const char *filename) {
    char path[COMMAND_SIZE];
    char buffer[BUFFER_SIZE];
    char checksum_text[32];
    char response[COMMAND_SIZE];
    long long file_size = 0;
    uint64_t checksum = 0;
    FILE *file;

    if (!valid_filename(filename)) {
        send_error(client_fd, "Invalid filename");
        log_event(client_id, "DOWNLOAD rejected invalid filename '%s'", filename);
        return;
    }

    pthread_mutex_lock(&file_mutex);
    build_storage_path(path, sizeof(path), filename);

    if (!file_size_bytes(path, &file_size) || !checksum_file(path, &checksum)) {
        pthread_mutex_unlock(&file_mutex);
        send_error(client_fd, "File not found");
        log_event(client_id, "DOWNLOAD failed for '%s'", filename);
        return;
    }

    file = fopen(path, "rb");
    if (file == NULL) {
        pthread_mutex_unlock(&file_mutex);
        send_error(client_fd, "Could not open file");
        log_event(client_id, "DOWNLOAD open failure for '%s'", filename);
        return;
    }
    pthread_mutex_unlock(&file_mutex);

    format_checksum(checksum, checksum_text, sizeof(checksum_text));
    snprintf(response, sizeof(response), "OK DOWNLOAD %s %lld %s\n", filename, file_size, checksum_text);
    send_line(client_fd, response);

    while (!feof(file)) {
        size_t read_count = fread(buffer, 1, sizeof(buffer), file);
        if (read_count > 0 && send_all(client_fd, buffer, read_count) <= 0) {
            fclose(file);
            log_event(client_id, "DOWNLOAD connection lost for '%s'", filename);
            return;
        }

        if (ferror(file)) {
            fclose(file);
            log_event(client_id, "DOWNLOAD read failure for '%s'", filename);
            return;
        }
    }

    fclose(file);

    count_download();
    log_event(client_id, "DOWNLOAD completed for '%s' (%lld bytes)", filename, file_size);
}

static void handle_metrics(int client_fd, int client_id) {
    char response[COMMAND_SIZE];

    pthread_mutex_lock(&stats_mutex);
    snprintf(
        response,
        sizeof(response),
        "OK METRICS active_clients=%d uploads=%llu downloads=%llu\n",
        active_clients,
        total_uploads,
        total_downloads
    );
    pthread_mutex_unlock(&stats_mutex);

    send_line(client_fd, response);
    log_event(client_id, "METRICS requested");
}

static void send_server_help(int client_fd) {
    send_line(client_fd, "OK HELP\n");
    send_line(client_fd, "LIST\n");
    send_line(client_fd, "STAT <filename>\n");
    send_line(client_fd, "UPLOAD <filename> <bytes> <fnv1a_checksum>\n");
    send_line(client_fd, "DOWNLOAD <filename>\n");
    send_line(client_fd, "DELETE <filename>\n");
    send_line(client_fd, "METRICS\n");
    send_line(client_fd, "QUIT\n");
    send_line(client_fd, "END\n");
}

static void process_command(int client_fd, int client_id, char *command) {
    char filename[MAX_FILENAME + 1];
    char checksum_input[32];
    long long file_size = 0;
    uint64_t checksum = 0;

    if (strcmp(command, "LIST") == 0) {
        handle_list(client_fd, client_id);
    } else if (sscanf(command, "STAT %160s", filename) == 1) {
        handle_stat(client_fd, client_id, filename);
    } else if (sscanf(command, "DELETE %160s", filename) == 1) {
        handle_delete(client_fd, client_id, filename);
    } else if (sscanf(command, "DOWNLOAD %160s", filename) == 1) {
        handle_download(client_fd, client_id, filename);
    } else if (sscanf(command, "UPLOAD %160s %lld %31s", filename, &file_size, checksum_input) == 3) {
        if (!parse_checksum(checksum_input, &checksum)) {
            send_error(client_fd, "Invalid checksum");
            log_event(client_id, "UPLOAD rejected invalid checksum");
            return;
        }
        handle_upload(client_fd, client_id, filename, file_size, checksum);
    } else if (strcmp(command, "METRICS") == 0) {
        handle_metrics(client_fd, client_id);
    } else if (strcmp(command, "HELP") == 0) {
        send_server_help(client_fd);
    } else {
        send_error(client_fd, "Unknown command");
        log_event(client_id, "Unknown command '%s'", command);
    }
}

static void *client_thread(void *argument) {
    client_context_t *context = argument;
    char command[COMMAND_SIZE];
    char welcome[COMMAND_SIZE];

    increment_active_clients();
    log_event(context->client_id, "connected from %s:%d", context->address, context->port);

    snprintf(
        welcome,
        sizeof(welcome),
        "WELCOME client_id=%d commands=HELP,LIST,STAT,UPLOAD,DOWNLOAD,DELETE,METRICS,QUIT\n",
        context->client_id
    );
    send_line(context->client_fd, welcome);

    while (receive_line(context->client_fd, command, sizeof(command))) {
        trim_newline(command);

        if (strcmp(command, "QUIT") == 0) {
            send_line(context->client_fd, "OK Goodbye\n");
            break;
        }

        process_command(context->client_fd, context->client_id, command);
    }

    close(context->client_fd);
    log_event(context->client_id, "disconnected");
    decrement_active_clients();
    free(context);
    return NULL;
}

static int parse_port(const char *text) {
    char *end = NULL;
    long port = strtol(text, &end, 10);

    if (end == text || *end != '\0' || port < 1024 || port > 65535) {
        fprintf(stderr, "Port must be an integer from 1024 to 65535\n");
        exit(EXIT_FAILURE);
    }

    return (int)port;
}

int main(int argc, char *argv[]) {
    int port;
    int server_fd;
    int reuse = 1;
    struct sockaddr_in server_address;

    if (argc != 2) {
        fprintf(stderr, "Usage: %s <port>\n", argv[0]);
        return EXIT_FAILURE;
    }

    signal(SIGPIPE, SIG_IGN);

    port = parse_port(argv[1]);
    if (!ensure_directory(STORAGE_DIR)) {
        die("mkdir");
    }

    server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd == -1) {
        die("socket");
    }

    if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) == -1) {
        die("setsockopt");
    }

    memset(&server_address, 0, sizeof(server_address));
    server_address.sin_family = AF_INET;
    server_address.sin_addr.s_addr = INADDR_ANY;
    server_address.sin_port = htons((uint16_t)port);

    if (bind(server_fd, (struct sockaddr *)&server_address, sizeof(server_address)) == -1) {
        die("bind");
    }

    if (listen(server_fd, 32) == -1) {
        die("listen");
    }

    printf("Server listening on port %d\n", port);
    log_event(0, "server started on port %d", port);

    while (1) {
        struct sockaddr_in client_address;
        socklen_t client_length = sizeof(client_address);
        client_context_t *context;
        pthread_t thread_id;

        int client_fd = accept(server_fd, (struct sockaddr *)&client_address, &client_length);
        if (client_fd == -1) {
            perror("accept");
            continue;
        }

        context = malloc(sizeof(*context));
        if (context == NULL) {
            close(client_fd);
            continue;
        }

        context->client_fd = client_fd;
        context->port = ntohs(client_address.sin_port);
        inet_ntop(AF_INET, &client_address.sin_addr, context->address, sizeof(context->address));

        pthread_mutex_lock(&stats_mutex);
        context->client_id = next_client_id++;
        pthread_mutex_unlock(&stats_mutex);

        if (pthread_create(&thread_id, NULL, client_thread, context) != 0) {
            close(client_fd);
            free(context);
            continue;
        }

        pthread_detach(thread_id);
    }

    close(server_fd);
    return EXIT_SUCCESS;
}
