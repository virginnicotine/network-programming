#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/event.h>
#include <sys/socket.h>
#include <unistd.h>

#define PORT 9000
#define MAX_CLIENTS 5
#define BUFFER_SIZE 4096
#define EVENT_COUNT 16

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

static int apply_changes(int kq, struct kevent *changes, int count) {
    int result;
    do {
        result = kevent(kq, changes, count, NULL, 0, NULL);
    } while (result == -1 && errno == EINTR);
    return result;
}

static void close_client(int kq, client_t *client) {
    if (client->fd == -1) return;

    struct kevent changes[2];
    EV_SET(&changes[0], client->fd, EVFILT_READ, EV_DELETE, 0, 0, NULL);
    EV_SET(&changes[1], client->fd, EVFILT_WRITE, EV_DELETE, 0, 0, NULL);
    apply_changes(kq, changes, 2);

    close(client->fd);
    client->fd = -1;
    client->length = 0;
    printf("клиент отключился\n");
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

    int kq = kqueue();
    if (kq == -1) {
        perror("kqueue");
        close(server_fd);
        return 1;
    }

    struct kevent change;
    EV_SET(&change, server_fd, EVFILT_READ, EV_ADD | EV_ENABLE, 0, 0, NULL);
    if (apply_changes(kq, &change, 1) == -1) {
        perror("kevent");
        close(kq);
        close(server_fd);
        return 1;
    }

    client_t clients[MAX_CLIENTS];
    for (int i = 0; i < MAX_CLIENTS; i++) {
        clients[i].fd = -1;
        clients[i].length = 0;
    }

    printf("kqueue-сервер запущен на порту %d\n", PORT);

    while (1) {
        struct kevent events[EVENT_COUNT];
        int count = kevent(kq, NULL, 0, events, EVENT_COUNT, NULL);
        if (count == -1) {
            if (errno == EINTR) continue;
            perror("kevent wait");
            break;
        }

        for (int e = 0; e < count; e++) {
            int fd = (int)events[e].ident;

            if (events[e].flags & EV_ERROR) {
                if (fd != server_fd) {
                    for (int i = 0; i < MAX_CLIENTS; i++) {
                        if (clients[i].fd == fd) close_client(kq, &clients[i]);
                    }
                }
                continue;
            }

            if (fd == server_fd) {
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

                    if (slot == -1 || set_nonblocking(client_fd) == -1) {
                        close(client_fd);
                        continue;
                    }

                    clients[slot].fd = client_fd;
                    clients[slot].length = 0;

                    EV_SET(&change, client_fd, EVFILT_READ, EV_ADD | EV_ENABLE, 0, 0, NULL);
                    if (apply_changes(kq, &change, 1) == -1) {
                        perror("register client");
                        close_client(kq, &clients[slot]);
                        continue;
                    }

                    printf("подключился клиент %d\n", slot + 1);
                }
                continue;
            }

            for (int i = 0; i < MAX_CLIENTS; i++) {
                client_t *client = &clients[i];
                if (client->fd != fd) continue;

                if (events[e].filter == EVFILT_READ) {
                    ssize_t received = recv(fd, client->buffer, BUFFER_SIZE, 0);
                    if (received == 0) {
                        close_client(kq, client);
                    } else if (received < 0) {
                        if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK) {
                            perror("recv");
                            close_client(kq, client);
                        }
                    } else {
                        client->length = (size_t)received;
                        struct kevent changes[2];
                        EV_SET(&changes[0], fd, EVFILT_READ, EV_DISABLE, 0, 0, NULL);
                        EV_SET(&changes[1], fd, EVFILT_WRITE, EV_ADD | EV_ENABLE, 0, 0, NULL);
                        if (apply_changes(kq, changes, 2) == -1) {
                            perror("enable write");
                            close_client(kq, client);
                        }
                    }
                } else if (events[e].filter == EVFILT_WRITE) {
                    ssize_t sent = send(fd, client->buffer, client->length, 0);
                    if (sent < 0) {
                        if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK) {
                            perror("send");
                            close_client(kq, client);
                        }
                    } else if (sent > 0) {
                        memmove(client->buffer, client->buffer + sent,
                                client->length - (size_t)sent);
                        client->length -= (size_t)sent;

                        if (client->length == 0) {
                            struct kevent changes[2];
                            EV_SET(&changes[0], fd, EVFILT_WRITE, EV_DELETE, 0, 0, NULL);
                            EV_SET(&changes[1], fd, EVFILT_READ, EV_ENABLE, 0, 0, NULL);
                            if (apply_changes(kq, changes, 2) == -1) {
                                perror("enable read");
                                close_client(kq, client);
                            }
                        }
                    }
                }
                break;
            }
        }
    }

    for (int i = 0; i < MAX_CLIENTS; i++) close_client(kq, &clients[i]);
    close(kq);
    close(server_fd);
    return 0;
}
