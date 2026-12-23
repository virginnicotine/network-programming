#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define PORT 9000

int main(int argc, char *argv[]) {
    int socket_fd;
    struct sockaddr_in address;
    char message[128];
    char response[256];
    const char *number = argc > 1 ? argv[1] : "тест";

    socket_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (socket_fd == -1) {
        perror("ошибка создания сокета");
        return 1;
    }

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(PORT);
    if (inet_pton(AF_INET, "127.0.0.1", &address.sin_addr) != 1) {
        fprintf(stderr, "неверный адрес сервера\n");
        close(socket_fd);
        return 1;
    }

    if (connect(socket_fd, (struct sockaddr *)&address, sizeof(address)) == -1) {
        perror("ошибка подключения");
        close(socket_fd);
        return 1;
    }

    snprintf(message, sizeof(message), "сообщение от клиента %s\n", number);
    if (send(socket_fd, message, strlen(message), 0) == -1) {
        perror("ошибка отправки");
        close(socket_fd);
        return 1;
    }

    shutdown(socket_fd, SHUT_WR);
    ssize_t count = recv(socket_fd, response, sizeof(response) - 1, 0);
    if (count > 0) {
        response[count] = '\0';
        printf("%s", response);
    }

    close(socket_fd);
    return 0;
}
