#include "protocol.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static void die(const char *message) {
    perror(message);
    exit(EXIT_FAILURE);
}

static int parse_checksum(const char *text, uint64_t *checksum) {
    unsigned long long parsed = 0;
    if (sscanf(text, "%llx", &parsed) != 1) {
        return 0;
    }
    *checksum = (uint64_t)parsed;
    return 1;
}

static void print_help(void) {
    printf("Commands:\n");
    printf("  HELP\n");
    printf("  LIST\n");
    printf("  STAT <remote_file>\n");
    printf("  UPLOAD <local_file>\n");
    printf("  DOWNLOAD <remote_file>\n");
    printf("  DELETE <remote_file>\n");
    printf("  METRICS\n");
    printf("  QUIT\n");
}

static void print_until_end(int socket_fd) {
    char line[COMMAND_SIZE];

    while (receive_line(socket_fd, line, sizeof(line))) {
        if (strcmp(line, "END") == 0) {
            break;
        }
        printf("%s\n", line);
    }
}

static int expect_ready(int socket_fd) {
    char response[COMMAND_SIZE];

    if (!receive_line(socket_fd, response, sizeof(response))) {
        printf("Server closed the connection\n");
        return 0;
    }

    if (strcmp(response, "READY") != 0) {
        printf("%s\n", response);
        return 0;
    }

    return 1;
}

static void print_single_response(int socket_fd) {
    char response[COMMAND_SIZE];

    if (receive_line(socket_fd, response, sizeof(response))) {
        printf("%s\n", response);
    } else {
        printf("Server closed the connection\n");
    }
}

static void upload_file(int socket_fd, const char *local_path) {
    char remote_name[MAX_FILENAME + 1];
    char checksum_text[32];
    char command[COMMAND_SIZE];
    char response[COMMAND_SIZE];
    char buffer[BUFFER_SIZE];
    long long size = 0;
    uint64_t checksum = 0;
    FILE *file;

    extract_basename(local_path, remote_name, sizeof(remote_name));
    if (!valid_filename(remote_name)) {
        printf("Invalid filename. Use letters, numbers, '.', '_' or '-'.\n");
        return;
    }

    if (!file_size_bytes(local_path, &size) || !checksum_file(local_path, &checksum)) {
        printf("Could not read %s: %s\n", local_path, strerror(errno));
        return;
    }

    format_checksum(checksum, checksum_text, sizeof(checksum_text));
    snprintf(command, sizeof(command), "UPLOAD %s %lld %s\n", remote_name, size, checksum_text);
    send_line(socket_fd, command);

    if (!expect_ready(socket_fd)) {
        return;
    }

    file = fopen(local_path, "rb");
    if (file == NULL) {
        printf("Could not open %s: %s\n", local_path, strerror(errno));
        return;
    }

    while (!feof(file)) {
        size_t read_count = fread(buffer, 1, sizeof(buffer), file);
        if (read_count > 0 && send_all(socket_fd, buffer, read_count) <= 0) {
            printf("Upload failed: connection closed\n");
            fclose(file);
            return;
        }

        if (ferror(file)) {
            printf("Upload failed: could not read local file\n");
            fclose(file);
            return;
        }
    }

    fclose(file);

    if (receive_line(socket_fd, response, sizeof(response))) {
        printf("%s\n", response);
        printf("local_checksum=%s bytes=%lld remote_name=%s\n", checksum_text, size, remote_name);
    }
}

static void build_download_path(char *path, size_t path_size, const char *filename) {
    snprintf(path, path_size, "%s/%s", DOWNLOAD_DIR, filename);
}

static void download_file(int socket_fd, const char *remote_name) {
    char command[COMMAND_SIZE];
    char response[COMMAND_SIZE];
    char returned_name[MAX_FILENAME + 1];
    char checksum_text[32];
    char path[COMMAND_SIZE];
    char buffer[BUFFER_SIZE];
    long long size = 0;
    long long remaining;
    uint64_t expected_checksum = 0;
    uint64_t actual_checksum = fnv1a_init();
    FILE *file;

    if (!valid_filename(remote_name)) {
        printf("Invalid filename. Use letters, numbers, '.', '_' or '-'.\n");
        return;
    }

    snprintf(command, sizeof(command), "DOWNLOAD %s\n", remote_name);
    send_line(socket_fd, command);

    if (!receive_line(socket_fd, response, sizeof(response))) {
        printf("Server closed the connection\n");
        return;
    }

    if (sscanf(response, "OK DOWNLOAD %160s %lld %31s", returned_name, &size, checksum_text) != 3) {
        printf("%s\n", response);
        return;
    }

    if (!parse_checksum(checksum_text, &expected_checksum)) {
        printf("Server returned an invalid checksum\n");
        return;
    }

    if (!ensure_directory(DOWNLOAD_DIR)) {
        printf("Could not create %s\n", DOWNLOAD_DIR);
        return;
    }

    build_download_path(path, sizeof(path), returned_name);
    file = fopen(path, "wb");
    if (file == NULL) {
        printf("Could not create %s: %s\n", path, strerror(errno));
        return;
    }

    remaining = size;
    while (remaining > 0) {
        size_t chunk = remaining < BUFFER_SIZE ? (size_t)remaining : BUFFER_SIZE;
        ssize_t received = recv(socket_fd, buffer, chunk, 0);

        if (received <= 0) {
            printf("Download interrupted\n");
            fclose(file);
            return;
        }

        if (fwrite(buffer, 1, (size_t)received, file) != (size_t)received) {
            printf("Could not write downloaded file\n");
            fclose(file);
            return;
        }

        actual_checksum = fnv1a_update(actual_checksum, (unsigned char *)buffer, (size_t)received);
        remaining -= received;
    }

    fclose(file);

    if (actual_checksum != expected_checksum) {
        char actual_text[32];
        format_checksum(actual_checksum, actual_text, sizeof(actual_text));
        printf("Checksum mismatch: expected=%s actual=%s\n", checksum_text, actual_text);
        return;
    }

    printf("Downloaded %s (%lld bytes, checksum=%s)\n", path, size, checksum_text);
}

static void pass_through_list_command(int socket_fd, const char *command) {
    send_line(socket_fd, command);
    print_until_end(socket_fd);
}

static void pass_through_single_command(int socket_fd, const char *command) {
    send_line(socket_fd, command);
    print_single_response(socket_fd);
}

static int handle_input(int socket_fd, char *input) {
    char argument[COMMAND_SIZE];
    char command[COMMAND_SIZE];

    if (strcmp(input, "HELP") == 0) {
        print_help();
    } else if (strcmp(input, "LIST") == 0) {
        pass_through_list_command(socket_fd, "LIST\n");
    } else if (strcmp(input, "METRICS") == 0) {
        pass_through_single_command(socket_fd, "METRICS\n");
    } else if (sscanf(input, "STAT %511s", argument) == 1) {
        snprintf(command, sizeof(command), "STAT %s\n", argument);
        pass_through_single_command(socket_fd, command);
    } else if (sscanf(input, "DELETE %511s", argument) == 1) {
        snprintf(command, sizeof(command), "DELETE %s\n", argument);
        pass_through_single_command(socket_fd, command);
    } else if (sscanf(input, "UPLOAD %511s", argument) == 1) {
        upload_file(socket_fd, argument);
    } else if (sscanf(input, "DOWNLOAD %511s", argument) == 1) {
        download_file(socket_fd, argument);
    } else if (strcmp(input, "QUIT") == 0) {
        send_line(socket_fd, "QUIT\n");
        print_single_response(socket_fd);
        return 0;
    } else {
        printf("Unknown command. Type HELP for commands.\n");
    }

    return 1;
}

static void run_client(int socket_fd) {
    char input[COMMAND_SIZE];
    char welcome[COMMAND_SIZE];

    if (receive_line(socket_fd, welcome, sizeof(welcome))) {
        printf("%s\n", welcome);
    }

    print_help();

    while (1) {
        printf("> ");
        fflush(stdout);

        if (fgets(input, sizeof(input), stdin) == NULL) {
            break;
        }

        trim_newline(input);

        if (!handle_input(socket_fd, input)) {
            break;
        }
    }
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
    const char *server_ip;
    int port;
    int socket_fd;
    struct sockaddr_in server_address;

    if (argc != 3) {
        fprintf(stderr, "Usage: %s <server_ip> <port>\n", argv[0]);
        return EXIT_FAILURE;
    }

    server_ip = argv[1];
    port = parse_port(argv[2]);

    socket_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (socket_fd == -1) {
        die("socket");
    }

    memset(&server_address, 0, sizeof(server_address));
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons((uint16_t)port);

    if (inet_pton(AF_INET, server_ip, &server_address.sin_addr) != 1) {
        fprintf(stderr, "Invalid server IP address\n");
        close(socket_fd);
        return EXIT_FAILURE;
    }

    if (connect(socket_fd, (struct sockaddr *)&server_address, sizeof(server_address)) == -1) {
        die("connect");
    }

    run_client(socket_fd);
    close(socket_fd);
    return EXIT_SUCCESS;
}

