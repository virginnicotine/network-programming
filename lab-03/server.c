#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define PORT 9000
#define LINE_SIZE 256

int send_all(int fd, const char *data, size_t length) {
    size_t sent = 0;

    while (sent < length) {
        ssize_t n = send(fd, data + sent, length - sent, 0);

        if (n > 0) {
            sent += (size_t)n;
        } else if (n == -1 && errno == EINTR) {
            continue;
        } else {
            return -1;
        }
    }

    return 0;
}

int calculate(const char *text, double *answer) {
    char *end;
    double first;
    double second;
    char operation;

    errno = 0;
    first = strtod(text, &end);
    if (end == text || errno == ERANGE) {
        return 0;
    }

    while (*end == ' ' || *end == '\t') {
        end++;
    }

    operation = *end;
    if (operation != '+' && operation != '-' &&
        operation != '*' && operation != '/') {
        return 0;
    }
    end++;

    while (*end == ' ' || *end == '\t') {
        end++;
    }

    char *second_start = end;
    errno = 0;
    second = strtod(second_start, &end);
    if (end == second_start || errno == ERANGE) {
        return 0;
    }

    while (*end == ' ' || *end == '\t' || *end == '\r') {
        end++;
    }

    if (*end != '\0') {
        return 0;
    }

    if (operation == '+') {
        *answer = first + second;
    } else if (operation == '-') {
        *answer = first - second;
    } else if (operation == '*') {
        *answer = first * second;
    } else {
        if (second == 0.0) {
            return -1;
        }
        *answer = first / second;
    }

    return 1;
}

void process_line(int client_fd, char *line) {
    char response[LINE_SIZE];
    double answer;
    int status;

    status = calculate(line, &answer);

    if (status == 1) {
        snprintf(response, sizeof(response), "OK %.10g\n", answer);
    } else if (status == -1) {
        snprintf(response, sizeof(response), "ERR division by zero\n");
    } else {
        snprintf(response, sizeof(response), "ERR invalid expression\n");
    }

    if (send_all(client_fd, response, strlen(response)) == -1) {
        perror("send");
    }
}

void handle_client(int client_fd) {
    char buffer[512];
    char line[LINE_SIZE];
    size_t line_length = 0;
    int too_long = 0;

    while (1) {
        ssize_t n = recv(client_fd, buffer, sizeof(buffer), 0);

        if (n == 0) {
            break;
        }

        if (n == -1) {
            if (errno == EINTR) {
                continue;
            }
            perror("recv");
            break;
        }

        for (ssize_t i = 0; i < n; i++) {
            if (buffer[i] == '\n') {
                if (too_long) {
                    const char *message = "ERR request too long\n";
                    send_all(client_fd, message, strlen(message));
                } else {
                    line[line_length] = '\0';
                    if (line_length > 0 && line[line_length - 1] == '\r') {
                        line[line_length - 1] = '\0';
                    }
                    process_line(client_fd, line);
                }

                line_length = 0;
                too_long = 0;
            } else if (!too_long) {
                if (line_length < sizeof(line) - 1) {
                    line[line_length++] = buffer[i];
                } else {
                    too_long = 1;
                    line_length = 0;
                }
            }
        }
    }
}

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

    printf("сервер-калькулятор запущен на порту %d\n", PORT);

    while (1) {
        struct sockaddr_in peer;
        socklen_t peer_len = sizeof(peer);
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

        if (inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof(ip)) == NULL) {
            perror("inet_ntop");
            close(client_fd);
            continue;
        }

        printf("подключился клиент %s:%d\n", ip, ntohs(peer.sin_port));
        handle_client(client_fd);
        close(client_fd);
        printf("клиент отключился\n");
    }

    close(server_fd);
    return 0;
}
