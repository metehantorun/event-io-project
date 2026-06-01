#include "logger.h"

// Log seviyesini string'e çeviriyoruz
static const char *level_str(LogLevel level) {
    switch (level) {
        case LOG_INFO:  return "INFO ";
        case LOG_WARN:  return "WARN ";
        case LOG_ERROR: return "ERROR";
        case LOG_DEBUG: return "DEBUG";
        default:        return "?????";
    }
}

// Şu anki zamanı formatlı olarak döndürüyor
static void get_timestamp(char *buf, size_t size) {
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    strftime(buf, size, "%Y-%m-%d %H:%M:%S", t);
}

// Arka planda çalışan log thread'i
// Kuyruğa gelen mesajları dosyaya ve konsola yazıyor
static void *logger_thread_func(void *arg) {
    Logger *logger = (Logger *)arg;

    while (1) {
        pthread_mutex_lock(&logger->mutex);

        // Kuyruk boşsa ve çalışıyorsak, mesaj gelene kadar bekle
        while (logger->head == NULL && logger->running) {
            pthread_cond_wait(&logger->cond, &logger->mutex);
        }

        // running = 0 ve kuyruk da boşsa çık
        if (!logger->running && logger->head == NULL) {
            pthread_mutex_unlock(&logger->mutex);
            break;
        }

        // Kuyruktaki ilk mesajı al
        LogNode *node = logger->head;
        logger->head = node->next;
        if (logger->head == NULL) {
            logger->tail = NULL;
        }

        pthread_mutex_unlock(&logger->mutex);

        // Mesajı dosyaya ve stdout'a yaz
        fputs(node->message, logger->file);
        fflush(logger->file);
        fputs(node->message, stdout);

        free(node);
    }

    return NULL;
}

// Logger'ı başlatıyoruz - dosyayı açıyoruz, thread ve mutex kuruyoruz
int logger_init(Logger *logger, const char *filename) {
    logger->file = fopen(filename, "a");
    if (!logger->file) {
        perror("log dosyası açılamadı");
        return -1;
    }

    logger->head    = NULL;
    logger->tail    = NULL;
    logger->running = 1;

    // Mutex ve condition variable başlat
    if (pthread_mutex_init(&logger->mutex, NULL) != 0) {
        perror("mutex_init");
        fclose(logger->file);
        return -1;
    }

    if (pthread_cond_init(&logger->cond, NULL) != 0) {
        perror("cond_init");
        pthread_mutex_destroy(&logger->mutex);
        fclose(logger->file);
        return -1;
    }

    // Log thread'ini başlat
    if (pthread_create(&logger->thread, NULL, logger_thread_func, logger) != 0) {
        perror("pthread_create (logger)");
        pthread_cond_destroy(&logger->cond);
        pthread_mutex_destroy(&logger->mutex);
        fclose(logger->file);
        return -1;
    }

    return 0;
}

// Mesaj kuyruğa ekleniyor, thread bunu alıp yazacak
void logger_log(Logger *logger, LogLevel level, const char *fmt, ...) {
    if (!logger || !logger->running) return;

    LogNode *node = (LogNode *)malloc(sizeof(LogNode));
    if (!node) return; // bellek yoksa sessizce geç

    // Mesajı formatla
    char ts[32];
    get_timestamp(ts, sizeof(ts));

    char body[900];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(body, sizeof(body), fmt, ap);
    va_end(ap);

    snprintf(node->message, sizeof(node->message), "[%s] [%s] %s\n",
             ts, level_str(level), body);
    node->next = NULL;

    // Mutex ile kuyruğa güvenli şekilde ekle
    pthread_mutex_lock(&logger->mutex);
    if (logger->tail == NULL) {
        logger->head = logger->tail = node;
    } else {
        logger->tail->next = node;
        logger->tail = node;
    }
    // Thread'i uyandır
    pthread_cond_signal(&logger->cond);
    pthread_mutex_unlock(&logger->mutex);
}

// Logger'ı düzgünce kapat - kuyruktaki mesajlar yazılsın
void logger_destroy(Logger *logger) {
    if (!logger) return;

    pthread_mutex_lock(&logger->mutex);
    logger->running = 0;
    pthread_cond_signal(&logger->cond); // thread'i son kez uyandır
    pthread_mutex_unlock(&logger->mutex);

    pthread_join(logger->thread, NULL);

    pthread_cond_destroy(&logger->cond);
    pthread_mutex_destroy(&logger->mutex);

    if (logger->file) {
        fclose(logger->file);
        logger->file = NULL;
    }
}
