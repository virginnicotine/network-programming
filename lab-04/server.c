#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#define PORT 9000
#define BACKLOG 10

typedef struct Client {
    int socket_fd;
    int number;
    struct Client *next;
} Client;

static pthread_mutex_t clients_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t clients_finished = PTHREAD_COND_INITIALIZER;
static Client *clients = NULL;
static int total_clients = 0;
static int active_threads = 0;
static volatile sig_atomic_t stop_server = 0;

static void handle_signal(int signal_number) {
    (void)signal_number;
    stop_server = 1;
}

static void remove_client(Client *client) {
    Client **current = &clients;
    while (*current != NULL) {
        if (*current == client) {
            *current = client->next;
            break;
        }
        current = &(*current)->next;
    }
}

static void *handle_client(void *argument) {
    Client *client = argument;
    char buffer[1024];
    char greeting[128];

    snprintf(greeting, sizeof(greeting),
             "подключение принято, ваш номер: %d\n", client->number);
    send(client->socket_fd, greeting, strlen(greeting), 0);

    while (1) {
        ssize_t count = recv(client->socket_fd, buffer, sizeof(buffer), 0);
        if (count > 0) {
            printf("клиент #%d: %.*s", client->number, (int)count, buffer);
            fflush(stdout);
        } else if (count == 0) {
            break;
        } else if (errno != EINTR) {
            perror("ошибка получения данных");
            break;
        }
    }

    pthread_mutex_lock(&clients_mutex);
    remove_client(client);
    close(client->socket_fd);
    free(client);
    active_threads--;
    pthread_cond_broadcast(&clients_finished);
    pthread_mutex_unlock(&clients_mutex);

    return NULL;
}

int main(void) {
    int server_fd;
    int reuse_address = 1;
    struct sockaddr_in address;
    struct sigaction action;
    pthread_attr_t attributes;

    memset(&action, 0, sizeof(action));
    action.sa_handler = handle_signal;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGINT, &action, NULL) == -1 ||
        sigaction(SIGTERM, &action, NULL) == -1) {
        perror("ошибка настройки сигналов");
        return 1;
    }

    server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd == -1) {
        perror("ошибка создания сокета");
        return 1;
    }

    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR,
               &reuse_address, sizeof(reuse_address));

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(PORT);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (bind(server_fd, (struct sockaddr *)&address, sizeof(address)) == -1) {
        perror("ошибка bind");
        close(server_fd);
        return 1;
    }
    if (listen(server_fd, BACKLOG) == -1) {
        perror("ошибка listen");
        close(server_fd);
        return 1;
    }

    if (pthread_attr_init(&attributes) != 0) {
        fprintf(stderr, "ошибка настройки потоков\n");
        close(server_fd);
        return 1;
    }
    if (pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED) != 0) {
        fprintf(stderr, "ошибка настройки detached-потоков\n");
        pthread_attr_destroy(&attributes);
        close(server_fd);
        return 1;
    }

    printf("сервер запущен на 127.0.0.1:%d\n", PORT);
    printf("для завершения нажмите ctrl+c\n");

    while (!stop_server) {
        fd_set read_fds;
        struct timeval timeout = {1, 0};
        FD_ZERO(&read_fds);
        FD_SET(server_fd, &read_fds);

        int ready = select(server_fd + 1, &read_fds, NULL, NULL, &timeout);
        if (ready == -1) {
            if (errno == EINTR) continue;
            perror("ошибка select");
            break;
        }
        if (ready == 0 || stop_server) continue;

        int client_fd = accept(server_fd, NULL, NULL);
        if (client_fd == -1) {
            if (errno == EINTR) continue;
            perror("ошибка accept");
            continue;
        }

        int no_sigpipe = 1;
        setsockopt(client_fd, SOL_SOCKET, SO_NOSIGPIPE,
                   &no_sigpipe, sizeof(no_sigpipe));

        Client *client = malloc(sizeof(Client));
        if (client == NULL) {
            fprintf(stderr, "не удалось выделить память\n");
            close(client_fd);
            continue;
        }

        pthread_mutex_lock(&clients_mutex);
        total_clients++;
        active_threads++;
        client->socket_fd = client_fd;
        client->number = total_clients;
        client->next = clients;
        clients = client;
        int client_number = client->number;
        pthread_mutex_unlock(&clients_mutex);

        pthread_t thread;
        int result = pthread_create(&thread, &attributes, handle_client, client);
        if (result != 0) {
            fprintf(stderr, "ошибка создания потока: %s\n", strerror(result));
            pthread_mutex_lock(&clients_mutex);
            remove_client(client);
            close(client_fd);
            free(client);
            active_threads--;
            pthread_cond_broadcast(&clients_finished);
            pthread_mutex_unlock(&clients_mutex);
            continue;
        }
        printf("подключился клиент #%d\n", client_number);
    }

    close(server_fd);
    printf("\nзавершение сервера: закрываю активные подключения\n");

    pthread_mutex_lock(&clients_mutex);
    for (Client *client = clients; client != NULL; client = client->next) {
        shutdown(client->socket_fd, SHUT_RDWR);
    }
    while (active_threads > 0) {
        pthread_cond_wait(&clients_finished, &clients_mutex);
    }
    pthread_mutex_unlock(&clients_mutex);

    pthread_attr_destroy(&attributes);
    pthread_mutex_destroy(&clients_mutex);
    pthread_cond_destroy(&clients_finished);

    printf("сервер завершен. всего подключений: %d\n", total_clients);
    return 0;
}
