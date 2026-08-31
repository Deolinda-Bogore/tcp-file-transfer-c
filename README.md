# TCP File Transfer System in C

This is a systems programming and networking project written in C. It implements a TCP client and a multi-client TCP server that exchange files through a small custom application protocol.

The project is designed to demonstrate practical C experience in areas relevant to information networking, information security, and systems programming.

## What It Demonstrates

- TCP socket programming with `socket`, `bind`, `listen`, `accept`, and `connect`
- Multi-client concurrency with POSIX threads
- File upload, download, listing, metadata lookup, and deletion
- File integrity verification with FNV-1a checksums
- Defensive filename validation to reduce path traversal risk
- Shared protocol helpers for reliable socket reads and writes
- Server-side activity logging
- Error handling for invalid commands, missing files, and interrupted transfers

## Project Structure

```text
.
├── Makefile
├── README.md
├── ROADMAP.md
├── client.c
├── protocol.c
├── protocol.h
├── sample.txt
└── server.c
```

## Build

```bash
make
```

Clean build outputs:

```bash
make clean
```

## Run

Start the server in one terminal:

```bash
./server 9000
```

Start the client in another terminal:

```bash
./client 127.0.0.1 9000
```

## Client Commands

```text
HELP
LIST
STAT <remote_file>
UPLOAD <local_file>
DOWNLOAD <remote_file>
DELETE <remote_file>
METRICS
QUIT
```

## Example Session

```text
> UPLOAD sample.txt
OK UPLOAD complete
local_checksum=0bddf4fe5f13b0f2 bytes=68 remote_name=sample.txt

> LIST
OK LIST
FILE sample.txt 68 0bddf4fe5f13b0f2

> STAT sample.txt
OK STAT sample.txt 68 0bddf4fe5f13b0f2

> METRICS
OK METRICS active_clients=1 uploads=1 downloads=0

> DOWNLOAD sample.txt
Downloaded client_downloads/sample.txt (68 bytes, checksum=0bddf4fe5f13b0f2)

> DELETE sample.txt
OK DELETE complete
```

## Protocol Summary

The client sends one command line at a time. For file transfers, metadata is sent before the bytes.

```text
UPLOAD <filename> <byte_count> <checksum>
DOWNLOAD <filename>
LIST
STAT <filename>
DELETE <filename>
METRICS
QUIT
```

For uploads, the server replies with `READY` before receiving file bytes. For downloads, the server sends:

```text
OK DOWNLOAD <filename> <byte_count> <checksum>
```

The checksum is a 64-bit FNV-1a checksum represented as hexadecimal text.

## Safety Choices

The server accepts only simple filenames containing letters, numbers, `.`, `_`, and `-`. It rejects hidden files, empty names, path separators, and names longer than `MAX_FILENAME`. Uploaded files are first written to a temporary path and renamed only after the checksum matches.

## Project Summary

This project can be summarized as:

> Built a multi-client TCP file transfer system in C using sockets, POSIX threads, file I/O, command parsing, checksum-based integrity verification, defensive filename validation, and server-side logging.

For a C experience form, this project supports describing experience with:

- Systems programming in C
- Networking/socket programming
- Object-style modular design through separated protocol, client, and server modules
- A large personal programming project with more than 1,000 lines of C/header source
- Other significant experience, if you can explain the design and implementation yourself
