#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define PORT 9000
#define BUFFER_SIZE 256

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

int receive_line(int fd, char *buffer, size_t size) {
    size_t received = 0;

    while (received < size - 1) {
        char symbol;
        ssize_t n = recv(fd, &symbol, 1, 0);

        if (n == 0) {
            if (received == 0) {
                return 0;
            }
            break;
        }

        if (n == -1) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }

        buffer[received++] = symbol;

        if (symbol == '\n') {
            break;
        }
    }

    buffer[received] = '\0';
    return (int)received;
}

int main(void) {
    int fd;
    struct sockaddr_in server_address;
    char expression[BUFFER_SIZE];
    char response[BUFFER_SIZE];

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd == -1) {
        perror("socket");
        return 1;
    }

    memset(&server_address, 0, sizeof(server_address));
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(PORT);

    if (inet_pton(AF_INET, "127.0.0.1",
                  &server_address.sin_addr) != 1) {
        fprintf(stderr, "не удалось преобразовать адрес сервера\n");
        close(fd);
        return 1;
    }

    while (connect(fd, (struct sockaddr *)&server_address,
                   sizeof(server_address)) == -1) {
        if (errno == EINTR) {
            continue;
        }
        perror("connect");
        close(fd);
        return 1;
    }

    printf("подключено к серверу-калькулятору\n");
    printf("вводите выражения, например 2 + 3. для выхода введите exit\n");

    while (1) {
        printf("> ");
        fflush(stdout);

        if (fgets(expression, sizeof(expression), stdin) == NULL) {
            break;
        }

        if (strcmp(expression, "exit\n") == 0 ||
            strcmp(expression, "exit") == 0) {
            break;
        }

        if (strchr(expression, '\n') == NULL) {
            fprintf(stderr, "слишком длинная строка\n");
            int ch;
            while ((ch = getchar()) != '\n' && ch != EOF) {
            }
            continue;
        }

        if (send_all(fd, expression, strlen(expression)) == -1) {
            perror("send");
            break;
        }

        int n = receive_line(fd, response, sizeof(response));
        if (n == -1) {
            perror("recv");
            break;
        }
        if (n == 0) {
            printf("сервер закрыл соединение\n");
            break;
        }

        printf("ответ сервера: %s", response);
    }

    close(fd);
    printf("соединение закрыто\n");
    return 0;
}
