#include <arpa/inet.h>
#include <CommonCrypto/CommonDigest.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PORT 9001
#define MAX_CLIENTS 2
#define MAX_FRAME 4096
#define GUID "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"

static const char base64_table[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static void base64_encode(const unsigned char *src, size_t len, char *out)
{
    size_t i, j = 0;
    for (i = 0; i + 2 < len; i += 3) {
        unsigned int n = ((unsigned int)src[i] << 16) |
                         ((unsigned int)src[i + 1] << 8) | src[i + 2];
        out[j++] = base64_table[(n >> 18) & 63];
        out[j++] = base64_table[(n >> 12) & 63];
        out[j++] = base64_table[(n >> 6) & 63];
        out[j++] = base64_table[n & 63];
    }
    if (i < len) {
        unsigned int n = (unsigned int)src[i] << 16;
        out[j++] = base64_table[(n >> 18) & 63];
        if (i + 1 < len) {
            n |= (unsigned int)src[i + 1] << 8;
            out[j++] = base64_table[(n >> 12) & 63];
            out[j++] = base64_table[(n >> 6) & 63];
            out[j++] = '=';
        } else {
            out[j++] = base64_table[(n >> 12) & 63];
            out[j++] = '=';
            out[j++] = '=';
        }
    }
    out[j] = '\0';
}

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

static int handshake(int fd)
{
    char request[8192];
    size_t used = 0;
    while (used < sizeof(request) - 1) {
        if (recv(fd, request + used, 1, 0) <= 0) return -1;
        used++;
        request[used] = '\0';
        if (used >= 4 && strstr(request, "\r\n\r\n") != NULL) break;
    }

    char *key_line = strstr(request, "Sec-WebSocket-Key:");
    if (key_line == NULL) return -1;
    key_line += strlen("Sec-WebSocket-Key:");
    while (*key_line == ' ') key_line++;

    char key[128] = {0};
    size_t k = 0;
    while (key_line[k] != '\0' && key_line[k] != '\r' &&
           key_line[k] != '\n' && k < sizeof(key) - 1) {
        key[k] = key_line[k];
        k++;
    }

    char source[256];
    snprintf(source, sizeof(source), "%s%s", key, GUID);
    unsigned char digest[CC_SHA1_DIGEST_LENGTH];
    CC_SHA1((const unsigned char *)source, (CC_LONG)strlen(source), digest);

    char accept[64];
    base64_encode(digest, sizeof(digest), accept);

    char response[512];
    snprintf(response, sizeof(response),
             "HTTP/1.1 101 Switching Protocols\r\n"
             "Upgrade: websocket\r\n"
             "Connection: Upgrade\r\n"
             "Sec-WebSocket-Accept: %s\r\n\r\n", accept);
    return send_all(fd, response, strlen(response));
}

static int send_frame(int fd, unsigned char opcode,
                      const unsigned char *payload, size_t len)
{
    unsigned char header[4];
    size_t header_len = 2;
    header[0] = (unsigned char)(0x80 | opcode);

    if (len < 126) {
        header[1] = (unsigned char)len;
    } else {
        header[1] = 126;
        header[2] = (unsigned char)(len >> 8);
        header[3] = (unsigned char)len;
        header_len = 4;
    }

    if (send_all(fd, header, header_len) < 0) return -1;
    return send_all(fd, payload, len);
}

static int receive_frame(int fd, unsigned char *opcode,
                         unsigned char *payload, size_t *length)
{
    unsigned char header[2], extended[8], mask[4];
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
    if (masked && read_exact(fd, mask, 4) < 0) return -1;
    if (read_exact(fd, payload, len) < 0) return -1;

    if (masked) {
        for (size_t i = 0; i < len; i++) payload[i] ^= mask[i % 4];
    }
    payload[len] = '\0';
    *length = len;
    return 0;
}

int main(void)
{
    int server = socket(AF_INET, SOCK_STREAM, 0);
    if (server < 0) {
        perror("socket");
        return 1;
    }

    int reuse = 1;
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(PORT);

    if (bind(server, (struct sockaddr *)&address, sizeof(address)) < 0 ||
        listen(server, 5) < 0) {
        perror("bind/listen");
        close(server);
        return 1;
    }

    int clients[MAX_CLIENTS] = {-1, -1};
    printf("WebSocket-сервер запущен на порту %d\n", PORT);
    printf("Ожидаю двух клиентов...\n");

    while (1) {
        fd_set readfds;
        FD_ZERO(&readfds);
        FD_SET(server, &readfds);
        int maxfd = server;

        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (clients[i] >= 0) {
                FD_SET(clients[i], &readfds);
                if (clients[i] > maxfd) maxfd = clients[i];
            }
        }

        if (select(maxfd + 1, &readfds, NULL, NULL, NULL) < 0) continue;

        if (FD_ISSET(server, &readfds)) {
            int fd = accept(server, NULL, NULL);
            if (fd >= 0) {
                int slot = -1;
                for (int i = 0; i < MAX_CLIENTS; i++)
                    if (clients[i] < 0) { slot = i; break; }

                if (slot < 0 || handshake(fd) < 0) {
                    close(fd);
                } else {
                    clients[slot] = fd;
                    printf("Клиент %d подключился\n", slot + 1);
                }
            }
        }

        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (clients[i] < 0 || !FD_ISSET(clients[i], &readfds)) continue;

            unsigned char payload[MAX_FRAME + 1], opcode;
            size_t len = 0;
            if (receive_frame(clients[i], &opcode, payload, &len) < 0) {
                printf("Клиент %d отключился\n", i + 1);
                close(clients[i]);
                clients[i] = -1;
                continue;
            }

            if (opcode == 0x8) {
                send_frame(clients[i], 0x8, payload, len);
                printf("Клиент %d закрыл соединение\n", i + 1);
                close(clients[i]);
                clients[i] = -1;
            } else if (opcode == 0x9) {
                send_frame(clients[i], 0xA, payload, len);
                printf("Ping от клиента %d, отправлен Pong\n", i + 1);
            } else if (opcode == 0x1) {
                printf("Клиент %d: %s\n", i + 1, payload);
                for (int j = 0; j < MAX_CLIENTS; j++) {
                    if (j != i && clients[j] >= 0)
                        send_frame(clients[j], 0x1, payload, len);
                }
            }
        }
    }

    close(server);
    return 0;
}
