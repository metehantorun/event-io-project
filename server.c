#include "server.h"

// Global sunucu pointer'ı - signal handler için lazım
static Server *g_server = NULL;

// SIGINT gelince buraya düşüyor, sunucuyu durdurmak için flag set ediyoruz
static void sigint_handler(int sig) {
    (void)sig; // unused uyarısını bastır
    if (g_server) {
        g_server->running = 0;
    }
    // epoll_wait'i uyandırmak için bir şey yapmaya gerek yok,
    // running=0 olunca event loop zaten çıkacak
}

// Socket'i non-blocking moda alıyoruz
// Blocking modda read() veri gelene kadar bekler - bu bizim için sorun olur
// Non-blocking modda hemen geri döner, EAGAIN ile "şimdi veri yok" der
int set_nonblocking(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags == -1) {
        perror("fcntl F_GETFL");
        return -1;
    }
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) == -1) {
        perror("fcntl F_SETFL");
        return -1;
    }
    return 0;
}

// İstemciyi clients dizisinden bul ve çıkar
void remove_client(Server *srv, int fd) {
    for (int i = 0; i < srv->client_count; i++) {
        if (srv->clients[i].fd == fd) {
            // İsim belirlenmişse diğerlerine ayrılma mesajı gönder
            if (srv->clients[i].name_set) {
                char leave[128];
                int llen = snprintf(leave, sizeof(leave),
                    "[Sistem] %s (%s) ayrıldı.\n",
                    srv->clients[i].nickname, srv->clients[i].sys_id);
                broadcast_message(srv, fd, leave, llen);
            }

            LOG_I(&srv->logger, "İstemci ayrıldı: %s:%d (%s / %s)",
                  srv->clients[i].ip, srv->clients[i].port,
                  srv->clients[i].name_set ? srv->clients[i].nickname : "-",
                  srv->clients[i].sys_id);

            // epoll'dan çıkar
            epoll_ctl(srv->epoll_fd, EPOLL_CTL_DEL, fd, NULL);
            close(fd);

            // Diziyi kaydır - son elemanı bu yere kopyala
            srv->clients[i] = srv->clients[srv->client_count - 1];
            srv->client_count--;
            return;
        }
    }
}

// Gelen mesajı diğer tüm istemcilere yolla (sender ve isim girmemişler hariç)
void broadcast_message(Server *srv, int sender_fd, const char *msg, int len) {
    for (int i = 0; i < srv->client_count; i++) {
        int target_fd = srv->clients[i].fd;
        if (target_fd == sender_fd) continue;       // kendine gönderme
        if (!srv->clients[i].name_set) continue;    // henüz isim girmemiş

        // write() non-blocking modda kısmi yazabilir veya EAGAIN dönebilir
        // Basitlik için şimdi tüm veriyi yazmaya çalışıyoruz
        int sent = 0;
        while (sent < len) {
            int n = write(target_fd, msg + sent, len - sent);
            if (n <= 0) {
                if (errno == EINTR) continue; // sinyal geldi, tekrar dene
                // Yazma hatası - bu client'ı sonra temizleriz
                break;
            }
            sent += n;
        }
    }
}

// Yeni bağlantıyı kabul ediyoruz
int accept_client(Server *srv) {
    struct sockaddr_in client_addr;
    socklen_t addr_len = sizeof(client_addr);

    int client_fd = accept(srv->listen_fd, (struct sockaddr *)&client_addr, &addr_len);
    if (client_fd < 0) {
        if (errno != EAGAIN && errno != EWOULDBLOCK) {
            perror("accept");
        }
        return -1;
    }

    // Client listesi doluysa reddet
    if (srv->client_count >= MAX_CLIENTS) {
        const char *msg = "Sunucu dolu, daha sonra tekrar deneyin.\n";
        write(client_fd, msg, strlen(msg));
        close(client_fd);
        LOG_W(&srv->logger, "Sunucu dolu - bağlantı reddedildi");
        return -1;
    }

    // Yeni client'ı non-blocking yap
    if (set_nonblocking(client_fd) < 0) {
        close(client_fd);
        return -1;
    }

    // epoll'a ekle - EPOLLIN: okunacak veri var sinyali
    struct epoll_event ev;
    ev.events   = EPOLLIN;
    ev.data.fd  = client_fd;
    if (epoll_ctl(srv->epoll_fd, EPOLL_CTL_ADD, client_fd, &ev) < 0) {
        perror("epoll_ctl add client");
        close(client_fd);
        return -1;
    }

    // Client bilgilerini kaydet
    Client *c = &srv->clients[srv->client_count++];
    c->fd       = client_fd;
    c->port     = ntohs(client_addr.sin_port);
    c->name_set = 0;
    c->nickname[0] = '\0';
    inet_ntop(AF_INET, &client_addr.sin_addr, c->ip, sizeof(c->ip));
    snprintf(c->sys_id, sizeof(c->sys_id), "kullanici%d", ++srv->next_id);

    LOG_I(&srv->logger, "Yeni bağlantı: %s:%d (%s) | Toplam: %d",
          c->ip, c->port, c->sys_id, srv->client_count);

    // Karşılama ekranı - isim girişi bekleniyor
    char welcome[256];
    int wlen = snprintf(welcome, sizeof(welcome),
        "\r\n=== Chat Server'a Hoş Geldiniz! ===\r\n"
        "Kimliğiniz : %s\r\n"
        "Kullanıcı adınızı girin: ",
        c->sys_id);
    write(client_fd, welcome, wlen);

    // Katılma duyurusu isim belirlendikten sonra yapılacak
    return client_fd;
}

// Bir istemciden gelen veriyi oku ve broadcast et
void handle_client_data(Server *srv, int fd) {
    char buf[BUFFER_SIZE];
    int n = read(fd, buf, sizeof(buf) - 1);

    if (n <= 0) {
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return;
        remove_client(srv, fd);
        return;
    }

    buf[n] = '\0';

    // Sondaki \r \n ve boşlukları temizle
    while (n > 0 && (buf[n-1] == '\n' || buf[n-1] == '\r' || buf[n-1] == ' '))
        buf[--n] = '\0';

    // İstemciyi bul
    Client *c = NULL;
    for (int i = 0; i < srv->client_count; i++) {
        if (srv->clients[i].fd == fd) { c = &srv->clients[i]; break; }
    }
    if (!c) return;

    // Henüz isim belirlenmemiş - ilk mesaj kullanıcı adıdır
    if (!c->name_set) {
        if (n == 0) {
            const char *prompt = "Ad boş olamaz. Tekrar girin: ";
            write(fd, prompt, strlen(prompt));
            return;
        }
        strncpy(c->nickname, buf, sizeof(c->nickname) - 1);
        c->nickname[sizeof(c->nickname) - 1] = '\0';
        c->name_set = 1;

        // Kullanıcıya onay
        char confirm[128];
        int clen = snprintf(confirm, sizeof(confirm),
            "\r\nHoş geldin, %s (%s)!\r\n", c->nickname, c->sys_id);
        write(fd, confirm, clen);

        // Diğerlerine katılma duyurusu
        char announce[128];
        int alen = snprintf(announce, sizeof(announce),
            "[Sistem] %s (%s) katıldı.\n", c->nickname, c->sys_id);
        broadcast_message(srv, fd, announce, alen);

        LOG_I(&srv->logger, "İsim belirlendi: %s (%s)", c->nickname, c->sys_id);
        return;
    }

    // Normal mesaj - formatla ve broadcast et
    char out[BUFFER_SIZE + 64];
    int out_len = snprintf(out, sizeof(out), "[%s (%s)] %s", c->nickname, c->sys_id, buf);

    if (out_len > 0 && out[out_len - 1] != '\n') {
        out[out_len++] = '\n';
        out[out_len]   = '\0';
    }

    LOG_D(&srv->logger, "Mesaj: %s (%s) -> \"%s\"", c->nickname, c->sys_id, buf);
    broadcast_message(srv, fd, out, out_len);
}

// Sunucuyu başlatıyoruz - socket oluştur, bind et, listen et
int server_init(Server *srv) {
    memset(srv, 0, sizeof(Server));
    srv->running = 1;

    // Önce logger'ı başlat
    if (logger_init(&srv->logger, LOG_FILE) < 0) {
        fprintf(stderr, "Logger başlatılamadı\n");
        return -1;
    }

    LOG_I(&srv->logger, "Sunucu başlatılıyor... port=%d", PORT);

    // TCP soketi oluştur
    srv->listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (srv->listen_fd < 0) {
        perror("socket");
        return -1;
    }

    // SO_REUSEADDR: sunucu kapanıp açılınca "Address already in use" hatasını önler
    int opt = 1;
    if (setsockopt(srv->listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        perror("setsockopt SO_REUSEADDR");
        close(srv->listen_fd);
        return -1;
    }

    // Dinleme soketini de non-blocking yapalım
    if (set_nonblocking(srv->listen_fd) < 0) {
        close(srv->listen_fd);
        return -1;
    }

    // Adres ve port'u bağla
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port        = htons(PORT);

    if (bind(srv->listen_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(srv->listen_fd);
        return -1;
    }

    // Bağlantı kuyruğu - en fazla 10 bekleyen bağlantı
    if (listen(srv->listen_fd, 10) < 0) {
        perror("listen");
        close(srv->listen_fd);
        return -1;
    }

    // epoll instance oluştur
    srv->epoll_fd = epoll_create1(0);
    if (srv->epoll_fd < 0) {
        perror("epoll_create1");
        close(srv->listen_fd);
        return -1;
    }

    // Dinleme soketini epoll'a ekle
    struct epoll_event ev;
    ev.events  = EPOLLIN;
    ev.data.fd = srv->listen_fd;
    if (epoll_ctl(srv->epoll_fd, EPOLL_CTL_ADD, srv->listen_fd, &ev) < 0) {
        perror("epoll_ctl listen_fd");
        close(srv->epoll_fd);
        close(srv->listen_fd);
        return -1;
    }

    LOG_I(&srv->logger, "Sunucu hazır. Dinleniyor: 0.0.0.0:%d", PORT);
    printf("[*] Chat sunucusu başladı. Port: %d\n", PORT);
    printf("[*] Çıkmak için Ctrl+C\n");

    return 0;
}

// Ana event loop - epoll ile olayları yönetiyoruz
void server_run(Server *srv) {
    struct epoll_event events[MAX_EVENTS];

    while (srv->running) {
        // epoll_wait burada bloklanıyor ve olay bekliyor
        // 500ms timeout koyuyoruz ki running flag'ini kontrol edebilelim
        int nfds = epoll_wait(srv->epoll_fd, events, MAX_EVENTS, 500);

        if (nfds < 0) {
            if (errno == EINTR) continue; // sinyal geldi, devam et
            perror("epoll_wait");
            break;
        }

        // epoll'dan gelen tüm olayları işle
        for (int i = 0; i < nfds; i++) {
            int ev_fd = events[i].data.fd;

            if (ev_fd == srv->listen_fd) {
                // Dinleme soketinde olay var demek yeni bağlantı geliyor
                // Bazen birden fazla bağlantı aynı anda gelebilir
                while (1) {
                    int cfd = accept_client(srv);
                    if (cfd < 0) break; // EAGAIN: şimdilik bitti
                }
            } else {
                // Mevcut bir istemciden veri geldi ya da bağlantı koptu
                if (events[i].events & (EPOLLHUP | EPOLLERR)) {
                    // Bağlantı kapandı ya da hata var
                    remove_client(srv, ev_fd);
                } else if (events[i].events & EPOLLIN) {
                    // Okunacak veri var
                    handle_client_data(srv, ev_fd);
                }
            }
        }
    }

    LOG_I(&srv->logger, "Sunucu event loop'u sonlandı.");
}

// Temizlik - açık kalan tüm bağlantıları kapat
void server_destroy(Server *srv) {
    LOG_I(&srv->logger, "Sunucu kapatılıyor... (%d istemci bağlıydı)", srv->client_count);

    // Tüm istemcilere veda mesajı gönder
    const char *bye = "[Sistem] Sunucu kapatılıyor...\n";
    for (int i = 0; i < srv->client_count; i++) {
        write(srv->clients[i].fd, bye, strlen(bye));
        close(srv->clients[i].fd);
    }

    if (srv->epoll_fd >= 0) close(srv->epoll_fd);
    if (srv->listen_fd >= 0) close(srv->listen_fd);

    logger_destroy(&srv->logger);
    printf("\n[*] Sunucu temiz şekilde kapatıldı.\n");
}

int main(void) {
    Server srv;

    // SIGINT (Ctrl+C) yakalamak için signal handler kur
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = sigint_handler;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    // SIGPIPE'ı yoksay - karşı taraf kapatırsa write() EPIPE değil -1 dönecek
    signal(SIGPIPE, SIG_IGN);

    g_server = &srv;

    if (server_init(&srv) < 0) {
        fprintf(stderr, "Sunucu başlatılamadı!\n");
        return 1;
    }

    server_run(&srv);
    server_destroy(&srv);

    return 0;
}
