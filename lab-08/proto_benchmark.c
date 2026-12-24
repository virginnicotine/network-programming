#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "message.pb-c.h"

#define ITERATIONS 100000

static double get_time(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1000000000.0;
}

int main(void)
{
    Chat__ChatMessage message = CHAT__CHAT_MESSAGE__INIT;
    message.id = 42;
    message.username = "student";
    message.text = "Hello from Protocol Buffers";
    message.timestamp = 1766500000;

    size_t proto_size = chat__chat_message__get_packed_size(&message);
    uint8_t *proto_data = malloc(proto_size);
    if (proto_data == NULL) {
        perror("malloc");
        return 1;
    }

    chat__chat_message__pack(&message, proto_data);

    char json[512];
    snprintf(json, sizeof(json),
             "{\"id\":%llu,\"username\":\"%s\",\"text\":\"%s\",\"timestamp\":%llu}",
             (unsigned long long)message.id, message.username, message.text,
             (unsigned long long)message.timestamp);

    size_t json_size = strlen(json);
    volatile unsigned long long check = 0;
    double start = get_time();

    for (int i = 0; i < ITERATIONS; i++) {
        chat__chat_message__pack(&message, proto_data);
        check += proto_data[i % proto_size];
    }

    double proto_encode = get_time() - start;
    start = get_time();

    for (int i = 0; i < ITERATIONS; i++) {
        Chat__ChatMessage *decoded =
            chat__chat_message__unpack(NULL, proto_size, proto_data);
        if (decoded == NULL) {
            fprintf(stderr, "Ошибка декодирования Protobuf\n");
            free(proto_data);
            return 1;
        }
        check += decoded->id;
        chat__chat_message__free_unpacked(decoded, NULL);
    }

    double proto_decode = get_time() - start;
    start = get_time();

    for (int i = 0; i < ITERATIONS; i++) {
        snprintf(json, sizeof(json),
                 "{\"id\":%llu,\"username\":\"%s\",\"text\":\"%s\",\"timestamp\":%llu}",
                 (unsigned long long)message.id, message.username, message.text,
                 (unsigned long long)message.timestamp);
        check += (unsigned char)json[i % json_size];
    }

    double json_encode = get_time() - start;
    start = get_time();

    for (int i = 0; i < ITERATIONS; i++) {
        unsigned long long id = 0, timestamp = 0;
        char username[64], text[128];
        int count = sscanf(json,
                           "{\"id\":%llu,\"username\":\"%63[^\"]\",\"text\":\"%127[^\"]\",\"timestamp\":%llu}",
                           &id, username, text, &timestamp);
        if (count != 4) {
            fprintf(stderr, "Ошибка разбора JSON\n");
            free(proto_data);
            return 1;
        }
        check += id + timestamp + (unsigned char)username[0] + (unsigned char)text[0];
    }

    double json_decode = get_time() - start;

    printf("Сравнение Protobuf и JSON (%d итераций)\n", ITERATIONS);
    printf("----------------------------------------\n");
    printf("Размер Protobuf: %zu байт\n", proto_size);
    printf("Размер JSON:     %zu байт\n", json_size);
    printf("\nВремя кодирования:\n");
    printf("Protobuf: %.6f сек.\n", proto_encode);
    printf("JSON:     %.6f сек.\n", json_encode);
    printf("\nВремя декодирования:\n");
    printf("Protobuf: %.6f сек.\n", proto_decode);
    printf("JSON:     %.6f сек.\n", json_decode);
    printf("\nКонтрольное значение: %llu\n", check);

    free(proto_data);
    return 0;
}
