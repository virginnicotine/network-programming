#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#define PORT 9000
#define MAX_CLIENTS 5
#define BUFFER_SIZE 4096

typedef struct {
    int fd;
    char buffer[BUFFER_SIZE];
    size_t length;
} client_t;

static int set_nonblocking(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags == -1) return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static void close_client(client_t *client) {
    if (client->fd != -1) {
        close(client->fd);
        client->fd = -1;
        client->length = 0;
        printf("клиент отключился\n");
    }
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);

    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd == -1) {
        perror("socket");
        return 1;
    }

    int reuse = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(PORT);

    if (bind(server_fd, (struct sockaddr *)&address, sizeof(address)) == -1 ||
        listen(server_fd, MAX_CLIENTS) == -1 ||
        set_nonblocking(server_fd) == -1) {
        perror("server setup");
        close(server_fd);
        return 1;
    }

    client_t clients[MAX_CLIENTS];
    for (int i = 0; i < MAX_CLIENTS; i++) {
        clients[i].fd = -1;
        clients[i].length = 0;
    }

    printf("select-сервер запущен на порту %d\n", PORT);

    while (1) {
        fd_set read_set;
        fd_set write_set;
        FD_ZERO(&read_set);
        FD_ZERO(&write_set);
        FD_SET(server_fd, &read_set);
        int max_fd = server_fd;

        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (clients[i].fd == -1) continue;

            if (clients[i].length == 0) {
                FD_SET(clients[i].fd, &read_set);
            } else {
                FD_SET(clients[i].fd, &write_set);
            }

            if (clients[i].fd > max_fd) max_fd = clients[i].fd;
        }

        int ready = select(max_fd + 1, &read_set, &write_set, NULL, NULL);
        if (ready == -1) {
            if (errno == EINTR) continue;
            perror("select");
            break;
        }

        if (FD_ISSET(server_fd, &read_set)) {
            while (1) {
                int client_fd = accept(server_fd, NULL, NULL);
                if (client_fd == -1) {
                    if (errno == EINTR) continue;
                    if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                    perror("accept");
                    break;
                }

                int slot = -1;
                for (int i = 0; i < MAX_CLIENTS; i++) {
                    if (clients[i].fd == -1) {
                        slot = i;
                        break;
                    }
                }

                if (slot == -1 || client_fd >= FD_SETSIZE ||
                    set_nonblocking(client_fd) == -1) {
                    close(client_fd);
                    continue;
                }

                clients[slot].fd = client_fd;
                clients[slot].length = 0;
                printf("подключился клиент %d\n", slot + 1);
            }
        }

        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (clients[i].fd == -1) continue;

            int fd = clients[i].fd;

            if (FD_ISSET(fd, &read_set)) {
                ssize_t count = recv(fd, clients[i].buffer, BUFFER_SIZE, 0);
                if (count == 0) {
                    close_client(&clients[i]);
                    continue;
                }
                if (count < 0) {
                    if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue;
                    perror("recv");
                    close_client(&clients[i]);
                    continue;
                }
                clients[i].length = (size_t)count;
            }

            if (clients[i].fd != -1 && FD_ISSET(fd, &write_set)) {
                ssize_t sent = send(fd, clients[i].buffer, clients[i].length, 0);
                if (sent < 0) {
                    if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue;
                    perror("send");
                    close_client(&clients[i]);
                    continue;
                }

                if (sent > 0) {
                    memmove(clients[i].buffer, clients[i].buffer + sent,
                            clients[i].length - (size_t)sent);
                    clients[i].length -= (size_t)sent;
                }
            }
        }
    }

    for (int i = 0; i < MAX_CLIENTS; i++) close_client(&clients[i]);
    close(server_fd);
    return 0;
}
