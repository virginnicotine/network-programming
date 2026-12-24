#include <arpa/inet.h>
#include <ctype.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

#define PORT 8080
#define BUFFER_SIZE 16384
#define MAX_ITEMS 20

typedef struct {
    int id;
    char name[100];
} Item;

Item items[MAX_ITEMS];
int item_count = 0;
int next_id = 1;

int send_all(int fd, const char *data, size_t length) {
    size_t sent = 0;

    while (sent < length) {
        ssize_t result = send(fd, data + sent, length - sent, 0);
        if (result <= 0) return -1;
        sent += (size_t)result;
    }

    return 0;
}

void send_response(int fd, int status, const char *status_text,
                   const char *type, const char *body) {
    char header[512];
    int body_length = (int)strlen(body);

    snprintf(header, sizeof(header),
             "HTTP/1.1 %d %s\r\n"
             "Content-Type: %s\r\n"
             "Content-Length: %d\r\n"
             "Connection: close\r\n"
             "\r\n",
             status, status_text, type, body_length);

    send_all(fd, header, strlen(header));
    send_all(fd, body, (size_t)body_length);
}

int read_request(int fd, char *buffer, size_t size) {
    int total = 0;
    int header_length = -1;
    int content_length = 0;

    while ((size_t)total < size - 1) {
        ssize_t received = recv(fd, buffer + total, size - 1 - (size_t)total, 0);
        if (received <= 0) return -1;

        total += (int)received;
        buffer[total] = '\0';

        char *end = strstr(buffer, "\r\n\r\n");
        if (end != NULL && header_length < 0) {
            header_length = (int)(end - buffer) + 4;

            char *line = strstr(buffer, "\r\n");
            while (line != NULL && line < end) {
                line += 2;
                if (strncasecmp(line, "Content-Length:", 15) == 0) {
                    content_length = atoi(line + 15);
                    break;
                }
                line = strstr(line, "\r\n");
            }
        }

        if (header_length >= 0 && total >= header_length + content_length) {
            return total;
        }
    }

    return -1;
}

int get_id(const char *path) {
    int id = 0;
    if (sscanf(path, "/api/items/%d", &id) == 1) return id;
    return 0;
}

int find_item(int id) {
    for (int i = 0; i < item_count; i++) {
        if (items[i].id == id) return i;
    }
    return -1;
}

int read_name(const char *body, char *name, size_t size) {
    const char *field = strstr(body, "\"name\"");
    if (field == NULL) return 0;

    const char *colon = strchr(field, ':');
    if (colon == NULL) return 0;

    const char *start = strchr(colon, '"');
    if (start == NULL) return 0;
    start++;

    const char *end = strchr(start, '"');
    if (end == NULL) return 0;

    size_t length = (size_t)(end - start);
    if (length == 0 || length >= size) return 0;

    memcpy(name, start, length);
    name[length] = '\0';
    return 1;
}

void handle_client(int client) {
    char request[BUFFER_SIZE] = {0};

    if (read_request(client, request, sizeof(request)) < 0) {
        send_response(client, 400, "Bad Request", "text/plain; charset=utf-8",
                      "Некорректный запрос");
        return;
    }

    char method[16] = {0};
    char path[256] = {0};

    if (sscanf(request, "%15s %255s", method, path) != 2) {
        send_response(client, 400, "Bad Request", "text/plain; charset=utf-8",
                      "Некорректная строка запроса");
        return;
    }

    char *body = strstr(request, "\r\n\r\n");
    body = body == NULL ? (char *)"" : body + 4;

    if (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0) {
        if (strcmp(method, "GET") != 0) {
            send_response(client, 400, "Bad Request", "text/plain; charset=utf-8",
                          "Для страницы используется GET");
            return;
        }

        FILE *file = fopen("public/index.html", "rb");
        if (file == NULL) {
            send_response(client, 404, "Not Found", "text/plain; charset=utf-8",
                          "Файл не найден");
            return;
        }

        char page[8192];
        size_t length = fread(page, 1, sizeof(page) - 1, file);
        page[length] = '\0';
        fclose(file);
        send_response(client, 200, "OK", "text/html; charset=utf-8", page);
        return;
    }

    if (strcmp(path, "/api/items") == 0) {
        if (strcmp(method, "GET") == 0) {
            char json[4096] = "[";
            size_t used = 1;

            for (int i = 0; i < item_count; i++) {
                char part[256];
                snprintf(part, sizeof(part), "%s{\"id\":%d,\"name\":\"%s\"}",
                         i == 0 ? "" : ",", items[i].id, items[i].name);
                size_t part_length = strlen(part);
                if (used + part_length + 2 < sizeof(json)) {
                    memcpy(json + used, part, part_length);
                    used += part_length;
                }
            }

            json[used++] = ']';
            json[used] = '\0';
            send_response(client, 200, "OK", "application/json; charset=utf-8", json);
            return;
        }

        if (strcmp(method, "POST") == 0) {
            char name[100];

            if (!read_name(body, name, sizeof(name)) || item_count >= MAX_ITEMS) {
                send_response(client, 400, "Bad Request",
                              "application/json; charset=utf-8",
                              "{\"error\":\"Некорректные данные\"}");
                return;
            }

            Item *item = &items[item_count++];
            item->id = next_id++;
            snprintf(item->name, sizeof(item->name), "%s", name);

            char json[256];
            snprintf(json, sizeof(json),
                     "{\"id\":%d,\"name\":\"%s\"}", item->id, item->name);
            send_response(client, 201, "Created", "application/json; charset=utf-8", json);
            return;
        }
    }

    int id = get_id(path);
    if (id > 0) {
        int index = find_item(id);

        if (strcmp(method, "GET") == 0) {
            if (index < 0) {
                send_response(client, 404, "Not Found",
                              "application/json; charset=utf-8",
                              "{\"error\":\"Запись не найдена\"}");
                return;
            }

            char json[256];
            snprintf(json, sizeof(json),
                     "{\"id\":%d,\"name\":\"%s\"}", items[index].id, items[index].name);
            send_response(client, 200, "OK", "application/json; charset=utf-8", json);
            return;
        }

        if (strcmp(method, "PUT") == 0) {
            char name[100];

            if (index < 0) {
                send_response(client, 404, "Not Found",
                              "application/json; charset=utf-8",
                              "{\"error\":\"Запись не найдена\"}");
                return;
            }

            if (!read_name(body, name, sizeof(name))) {
                send_response(client, 400, "Bad Request",
                              "application/json; charset=utf-8",
                              "{\"error\":\"Некорректные данные\"}");
                return;
            }

            snprintf(items[index].name, sizeof(items[index].name), "%s", name);

            char json[256];
            snprintf(json, sizeof(json),
                     "{\"id\":%d,\"name\":\"%s\"}", items[index].id, items[index].name);
            send_response(client, 200, "OK", "application/json; charset=utf-8", json);
            return;
        }

        if (strcmp(method, "DELETE") == 0) {
            if (index < 0) {
                send_response(client, 404, "Not Found",
                              "application/json; charset=utf-8",
                              "{\"error\":\"Запись не найдена\"}");
                return;
            }

            for (int i = index; i < item_count - 1; i++) {
                items[i] = items[i + 1];
            }
            item_count--;

            send_response(client, 200, "OK", "application/json; charset=utf-8",
                          "{\"result\":\"Запись удалена\"}");
            return;
        }
    }

    send_response(client, 404, "Not Found", "application/json; charset=utf-8",
                  "{\"error\":\"Маршрут не найден\"}");
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);

    int server = socket(AF_INET, SOCK_STREAM, 0);
    if (server < 0) {
        perror("socket");
        return 1;
    }

    int option = 1;
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &option, sizeof(option));

    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(PORT);

    if (bind(server, (struct sockaddr *)&address, sizeof(address)) < 0) {
        perror("bind");
        close(server);
        return 1;
    }

    if (listen(server, 10) < 0) {
        perror("listen");
        close(server);
        return 1;
    }

    printf("HTTP-сервер запущен: http://127.0.0.1:%d\n", PORT);

    while (1) {
        int client = accept(server, NULL, NULL);
        if (client < 0) {
            perror("accept");
            continue;
        }

        handle_client(client);
        close(client);
    }

    close(server);
    return 0;
}
