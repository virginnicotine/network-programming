#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define PORT "8080"
#define BUFFER_SIZE 8192

int send_all(int fd, const char *data, size_t length) {
    size_t sent = 0;

    while (sent < length) {
        ssize_t result = send(fd, data + sent, length - sent, 0);
        if (result <= 0) return -1;
        sent += (size_t)result;
    }

    return 0;
}

void make_request(const char *method, const char *path, const char *body) {
    struct addrinfo hints;
    struct addrinfo *server_info = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo("127.0.0.1", PORT, &hints, &server_info) != 0) {
        printf("Не удалось найти сервер\n");
        return;
    }

    int client = socket(server_info->ai_family,
                       server_info->ai_socktype,
                       server_info->ai_protocol);

    if (client < 0 || connect(client, server_info->ai_addr,
                              server_info->ai_addrlen) < 0) {
        perror("connect");
        if (client >= 0) close(client);
        freeaddrinfo(server_info);
        return;
    }

    freeaddrinfo(server_info);

    char request[BUFFER_SIZE];
    int body_length = (int)strlen(body);

    snprintf(request, sizeof(request),
             "%s %s HTTP/1.1\r\n"
             "Host: 127.0.0.1\r\n"
             "Content-Type: application/json\r\n"
             "Content-Length: %d\r\n"
             "Connection: close\r\n"
             "\r\n"
             "%s",
             method, path, body_length, body);

    if (send_all(client, request, strlen(request)) < 0) {
        perror("send");
        close(client);
        return;
    }

    char response[BUFFER_SIZE] = {0};
    size_t total = 0;
    ssize_t received;

    while (total < sizeof(response) - 1 &&
           (received = recv(client, response + total,
                            sizeof(response) - 1 - total, 0)) > 0) {
        total += (size_t)received;
    }

    response[total] = '\0';
    close(client);

    char *line_end = strstr(response, "\r\n");
    if (line_end != NULL) *line_end = '\0';

    printf("%s %s\n", method, path);
    printf("%s\n", response[0] == '\0' ? "Ответ не получен" : response);

    char *body_start = strstr(response, "\r\n\r\n");
    if (body_start != NULL) {
        printf("%s\n", body_start + 4);
    }

    printf("\n");
}

int main(void) {
    printf("Проверка REST API\n\n");

    make_request("GET", "/api/items", "");
    make_request("POST", "/api/items", "{\"name\":\"Первая запись\"}");
    make_request("GET", "/api/items", "");
    make_request("PUT", "/api/items/1", "{\"name\":\"Обновлённая запись\"}");
    make_request("GET", "/api/items/1", "");
    make_request("DELETE", "/api/items/1", "");
    make_request("GET", "/api/items", "");

    return 0;
}
