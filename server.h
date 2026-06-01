#ifndef SERVER_H
#define SERVER_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/epoll.h>
#include <pthread.h>

#include "logger.h"

#define PORT          8080
#define MAX_CLIENTS   64
#define MAX_EVENTS    64
#define BUFFER_SIZE   1024
#define LOG_FILE      "server.log"

// Bağlı istemci bilgilerini tutan yapı
typedef struct {
    int  fd;           // socket file descriptor
    char ip[INET_ADDRSTRLEN];
    int  port;
    char sys_id[32];   // sistem tarafından atanan ID (kullanici1, kullanici2...)
    char nickname[32]; // kullanıcının seçtiği ad
    int  name_set;     // 0: isim bekleniyor, 1: isim belirlendi
} Client;

// Sunucu ana yapısı
typedef struct {
    int      listen_fd; // dinleme soketi
    int      epoll_fd;  // epoll instance
    Client   clients[MAX_CLIENTS];
    int      client_count;
    int      next_id;   // her yeni bağlantıda artan ID sayacı
    Logger   logger;
    volatile int running; // SIGINT gelince 0 yapıyoruz
} Server;

// Fonksiyon bildirimleri
int  server_init(Server *srv);
void server_run(Server *srv);
void server_destroy(Server *srv);

int  accept_client(Server *srv);
void remove_client(Server *srv, int fd);
void broadcast_message(Server *srv, int sender_fd, const char *msg, int len);
void handle_client_data(Server *srv, int fd);
int  set_nonblocking(int fd);

#endif
