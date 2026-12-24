#include <arpa/inet.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PORT 9001
#define MAX_FRAME 4096

static int send_all(int fd, const void *data, size_t len)
{
    const unsigned char *p = data;
    while (len > 0) {
        ssize_t sent = send(fd, p, len, 0);
        if (sent <= 0) return -1;
        p += sent;
        len -= (size_t)sent;
    }
    return 0;
}

static int read_exact(int fd, unsigned char *buf, size_t len)
{
    size_t received = 0;
    while (received < len) {
        ssize_t n = recv(fd, buf + received, len - received, 0);
        if (n <= 0) return -1;
        received += (size_t)n;
    }
    return 0;
}

static int send_frame(int fd, unsigned char opcode,
                      const unsigned char *payload, size_t len)
{
    unsigned char frame[MAX_FRAME + 16];
    unsigned char mask[4];
    arc4random_buf(mask, sizeof(mask));

    size_t header_len = 2;
    frame[0] = (unsigned char)(0x80 | opcode);

    if (len < 126) {
        frame[1] = (unsigned char)(0x80 | len);
    } else {
        frame[1] = 0xFE;
        frame[2] = (unsigned char)(len >> 8);
        frame[3] = (unsigned char)len;
        header_len = 4;
    }

    memcpy(frame + header_len, mask, 4);
    header_len += 4;

    for (size_t i = 0; i < len; i++)
        frame[header_len + i] = payload[i] ^ mask[i % 4];

    return send_all(fd, frame, header_len + len);
}

static int receive_frame(int fd, unsigned char *opcode,
                         unsigned char *payload, size_t *length)
{
    unsigned char header[2], extended[8];
    if (read_exact(fd, header, 2) < 0) return -1;

    *opcode = header[0] & 0x0F;
    size_t len = header[1] & 0x7F;
    int masked = (header[1] & 0x80) != 0;

    if (len == 126) {
        if (read_exact(fd, extended, 2) < 0) return -1;
        len = ((size_t)extended[0] << 8) | extended[1];
    } else if (len == 127) {
        if (read_exact(fd, extended, 8) < 0) return -1;
        len = 0;
        for (int i = 0; i < 8; i++) len = (len << 8) | extended[i];
    }

    if (len > MAX_FRAME) return -1;

    unsigned char mask[4];
    if (masked && read_exact(fd, mask, 4) < 0) return -1;
    if (read_exact(fd, payload, len) < 0) return -1;

    if (masked) {
        for (size_t i = 0; i < len; i++) payload[i] ^= mask[i % 4];
    }
    payload[len] = '\0';
    *length = len;
    return 0;
}

static int connect_websocket(void)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(PORT);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

    if (connect(fd, (struct sockaddr *)&address, sizeof(address)) < 0) {
        perror("connect");
        close(fd);
        return -1;
    }

    const char *request =
        "GET /chat HTTP/1.1\r\n"
        "Host: 127.0.0.1:9001\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
        "Sec-WebSocket-Version: 13\r\n\r\n";

    if (send_all(fd, request, strlen(request)) < 0) {
        close(fd);
        return -1;
    }

    char response[2048];
    size_t used = 0;
    while (used < sizeof(response) - 1) {
        if (recv(fd, response + used, 1, 0) <= 0) {
            close(fd);
            return -1;
        }
        used++;
        response[used] = '\0';
        if (strstr(response, "\r\n\r\n") != NULL) break;
    }

    if (strncmp(response, "HTTP/1.1 101", 12) != 0) {
        fprintf(stderr, "Ошибка WebSocket handshake:\n%s\n", response);
        close(fd);
        return -1;
    }

    printf("Подключено к WebSocket-серверу.\n");
    return fd;
}

int main(void)
{
    int fd = connect_websocket();
    if (fd < 0) return 1;

    printf("Пиши сообщения для второго клиента. Команды: /ping, /quit\n");

    while (1) {
        fd_set readfds;
        FD_ZERO(&readfds);
        FD_SET(fd, &readfds);
        FD_SET(STDIN_FILENO, &readfds);

        int maxfd = fd > STDIN_FILENO ? fd : STDIN_FILENO;
        if (select(maxfd + 1, &readfds, NULL, NULL, NULL) < 0) continue;

        if (FD_ISSET(fd, &readfds)) {
            unsigned char payload[MAX_FRAME + 1], opcode;
            size_t len = 0;
            if (receive_frame(fd, &opcode, payload, &len) < 0) {
                printf("Соединение закрыто сервером.\n");
                break;
            }

            if (opcode == 0x1) {
                printf("Сообщение: %s\n", payload);
            } else if (opcode == 0x9) {
                send_frame(fd, 0xA, payload, len);
            } else if (opcode == 0x8) {
                printf("Сервер закрыл соединение.\n");
                break;
            } else if (opcode == 0xA) {
                printf("Pong получен.\n");
            }
        }

        if (FD_ISSET(STDIN_FILENO, &readfds)) {
            char line[MAX_FRAME];
            if (fgets(line, sizeof(line), stdin) == NULL) break;
            line[strcspn(line, "\n")] = '\0';

            if (strcmp(line, "/quit") == 0) {
                send_frame(fd, 0x8, NULL, 0);
                break;
            } else if (strcmp(line, "/ping") == 0) {
                const unsigned char ping[] = "ping";
                send_frame(fd, 0x9, ping, sizeof(ping) - 1);
            } else if (line[0] != '\0') {
                send_frame(fd, 0x1, (const unsigned char *)line, strlen(line));
            }
        }
    }

    close(fd);
    return 0;
}
