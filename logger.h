#ifndef LOGGER_H
#define LOGGER_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <stdarg.h>

// Log seviyeleri - basit tutuyoruz
typedef enum {
    LOG_INFO,
    LOG_WARN,
    LOG_ERROR,
    LOG_DEBUG
} LogLevel;

// Log kuyruğu için düğüm yapısı
// Mesajları thread'ler arası güvenli iletmek için kullanıyoruz
typedef struct LogNode {
    char message[1024];
    struct LogNode *next;
} LogNode;

// Logger ana yapısı
typedef struct {
    FILE *file;
    pthread_t thread;
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    LogNode *head;
    LogNode *tail;
    int running;
} Logger;

// Fonksiyon bildirimleri
int  logger_init(Logger *logger, const char *filename);
void logger_log(Logger *logger, LogLevel level, const char *fmt, ...);
void logger_destroy(Logger *logger);

// Kısa yollar - her seferinde level yazmamak için
#define LOG_I(logger, ...) logger_log(logger, LOG_INFO,  __VA_ARGS__)
#define LOG_W(logger, ...) logger_log(logger, LOG_WARN,  __VA_ARGS__)
#define LOG_E(logger, ...) logger_log(logger, LOG_ERROR, __VA_ARGS__)
#define LOG_D(logger, ...) logger_log(logger, LOG_DEBUG, __VA_ARGS__)

#endif
