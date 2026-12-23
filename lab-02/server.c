#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define PORT 9000
#define CLIENTS_COUNT 3

int main(void) {
    int server_fd;
    int reuse = 1;
    struct sockaddr_in address;

    signal(SIGPIPE, SIG_IGN);

    server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd == -1) {
        perror("socket");
        return 1;
    }

    if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR,
                   &reuse, sizeof(reuse)) == -1) {
        perror("setsockopt");
        close(server_fd);
        return 1;
    }

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(PORT);
    address.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(server_fd, (struct sockaddr *)&address,
             sizeof(address)) == -1) {
        perror("bind");
        close(server_fd);
        return 1;
    }

    if (listen(server_fd, 16) == -1) {
        perror("listen");
        close(server_fd);
        return 1;
    }

    printf("сервер запущен на порту %d\n", PORT);

    for (int i = 0; i < CLIENTS_COUNT; i++) {
        struct sockaddr_in peer;
        socklen_t peer_len;
        int client_fd;

        while (1) {
            peer_len = sizeof(peer);
            client_fd = accept(server_fd,
                               (struct sockaddr *)&peer,
                               &peer_len);

            if (client_fd != -1) {
                break;
            }

            if (errno == EINTR) {
                continue;
            }

            perror("accept");
            close(server_fd);
            return 1;
        }

        char ip[INET_ADDRSTRLEN];

        if (inet_ntop(AF_INET, &peer.sin_addr,
                      ip, sizeof(ip)) == NULL) {
            perror("inet_ntop");
            close(client_fd);
            continue;
        }

        int port = ntohs(peer.sin_port);

        printf("клиент %d: %s:%d\n", i + 1, ip, port);

        char message[128];
        snprintf(message, sizeof(message),
                 "hello, %s:%d\n", ip, port);

        size_t sent = 0;
        size_t message_len = strlen(message);

        while (sent < message_len) {
            ssize_t result = send(client_fd,
                                  message + sent,
                                  message_len - sent, 0);

            if (result > 0) {
                sent += (size_t)result;
            } else if (result == -1 && errno == EINTR) {
                continue;
            } else {
                perror("send");
                break;
            }
        }

        close(client_fd);
    }

    printf("обслужены три клиента, сервер завершает работу\n");

    close(server_fd);
    return 0;
}
