# Project Roadmap

This project is now a substantial C networking project. Use the remaining milestones to make it even stronger and more clearly yours.

## Completed

- Single-client TCP connection
- Multi-client server using POSIX threads
- `LIST`, `STAT`, `UPLOAD`, `DOWNLOAD`, `DELETE`, `METRICS`, and `QUIT`
- Shared protocol helpers in `protocol.c` and `protocol.h`
- FNV-1a checksum verification for upload/download integrity
- Server storage directory
- Client download directory
- Server activity logging
- Filename validation
- Strict compilation with `-Wall -Wextra -Werror -std=c11 -pedantic`

## Next Milestone: Own The Code

- Read `protocol.c` and explain `send_all`, `receive_line`, and FNV-1a checksums
- Read `server.c` and explain the client thread lifecycle
- Read `client.c` and explain the upload/download flow
- Add comments in your own words where needed
- Record a short terminal demo showing upload, list, stat, download, delete

## Next Milestone: Security Upgrade

- Add authentication with a simple shared token
- Add per-client upload size limits
- Add overwrite protection for existing files
- Add rate limiting for repeated invalid commands
- Add better server shutdown handling with signals

## Next Milestone: Testing

- Add a shell smoke test for build, upload, list, download, delete
- Add a large-file test
- Add invalid filename tests
- Add concurrent-client tests

## Next Milestone: Technical Write-Up

Write a one-page summary covering:

- Problem statement
- Architecture
- Protocol design
- Concurrency model
- Integrity verification
- Security considerations
- What you learned about C systems programming

