# Event-Driven Asenkron I/O Chat Sunucusu

C ve POSIX/Linux API kullanarak geliştirilmiş, epoll tabanlı çok istemcili chat sunucusu.

---

## Amaç

Bu proje, Linux sistem programlamanın temel kavramlarını — epoll, non-blocking I/O, POSIX thread, mutex, TCP soket programlama — tek bir çalışan uygulama üzerinde göstermek amacıyla geliştirilmiştir.

Uygulama, aynı anda birden fazla istemcinin bağlanıp birbirleriyle mesajlaşabildiği bir broadcast chat sunucusudur. Tek bir thread'in event loop'u yönetmesi, ikinci bir thread'in ise log yazmayı üstlenmesi mimarinin temel tasarım kararıdır.

---

## Tasarım

```
project/
├── server.c       → Ana sunucu mantığı, event loop, istemci yönetimi
├── server.h       → Sunucu yapıları ve fonksiyon bildirimleri
├── logger.c       → Thread-safe asenkron log sistemi
├── logger.h       → Logger yapısı ve makrolar
├── Makefile       → Derleme kuralları
├── test_clients.sh→ 10 istemciyle otomatik test scripti
└── README.md      → Bu dosya
```

**Akış:**

```
main()
 ├─ server_init()   → Socket oluştur, epoll kur, logger başlat
 ├─ server_run()    → Ana event loop (epoll_wait döngüsü)
 │    ├─ Yeni bağlantı → accept_client()
 │    └─ Veri geldi  → handle_client_data() → broadcast_message()
 └─ server_destroy() → Temizlik
```

---

## Kullanılan Sistem Programlama Kavramları

| Kavram | Kullanım Yeri | Açıklama |
|---|---|---|
| `epoll` | server.c | Çok FD'yi tek event loop ile izleme |
| Non-blocking I/O | server.c | `O_NONBLOCK` ile soket ayarı |
| TCP Socket | server.c | `socket()`, `bind()`, `listen()`, `accept()` |
| `pthread` | logger.c | Ayrı log yazma thread'i |
| `pthread_mutex` | logger.c | Log kuyruğuna thread-safe erişim |
| `pthread_cond` | logger.c | Thread'i uyandırma/uyutma |
| Signal Handling | server.c | SIGINT/SIGTERM ile temiz kapanma |
| `SO_REUSEADDR` | server.c | Port tekrar kullanımı |
| `SIGPIPE` ignore | server.c | Kopuk bağlantıya yazma hatası yönetimi |

---

## İstemci Kimlik Sistemi

Her bağlanan istemciye sistem tarafından otomatik olarak monoton artan bir ID atanır (`kullanici1`, `kullanici2`, ...). Bağlanma sırasına göre verilir, fd numarasından bağımsızdır.

Bağlantı kurulduktan sonra kullanıcıdan bir takma ad girmesi istenir. Mesajlar her iki kimliği birden gösterir:

```
[Sistem] Ahmet (kullanici1) katıldı.
[Ahmet (kullanici1)] merhaba
[Sistem] Ahmet (kullanici1) ayrıldı.
```

---

## Event-Driven Yapı

Geleneksel yaklaşımda her istemci için ayrı bir thread açılır. Bu, 100 istemcide 100 thread demektir ve yüksek bellek tüketimi anlamına gelir.

Event-driven yaklaşımda ise tek bir thread, tüm dosya tanımlayıcılarını (FD) izler ve "kimin verisi hazır?" sorusunu sorarak yalnızca hazır olana hizmet verir.

```
┌─────────────────────────────────────────────────┐
│                  Event Loop                      │
│                                                  │
│   epoll_wait() ────> [olay bekleniyor...]        │
│         │                                        │
│         └─> FD olayı geldi!                      │
│               ├─ listen_fd → accept_client()     │
│               └─ client_fd → handle_client_data()│
└─────────────────────────────────────────────────┘
```

---

## epoll Kullanımı

Bu projede `select` veya `poll` yerine **epoll** tercih edildi. Nedenleri:

| Özellik | select/poll | epoll |
|---|---|---|
| FD başına maliyet | O(n) — hepsini tarar | O(1) — sadece hazır olanı verir |
| FD limiti | select: 1024 sabit | Yok (sistem limiti kadar) |
| Kernel çağrıları | Her döngüde FD listesi kopyalanır | FD bir kez eklenir, sonra izlenir |
| Büyük istemci sayısı | Yavaşlar | Performansı stabil kalır |

**Kodda epoll kullanımı:**

```c
// 1. Instance oluştur
int epoll_fd = epoll_create1(0);

// 2. İzlenecek FD'yi ekle
struct epoll_event ev;
ev.events  = EPOLLIN;
ev.data.fd = client_fd;
epoll_ctl(epoll_fd, EPOLL_CTL_ADD, client_fd, &ev);

// 3. Event loop - olayları bekle
int nfds = epoll_wait(epoll_fd, events, MAX_EVENTS, 500);
for (int i = 0; i < nfds; i++) {
    // events[i].data.fd hangi FD'den olay geldi
}
```

---

## Non-blocking I/O

| Özellik | Blocking I/O | Non-blocking I/O |
|---|---|---|
| Davranış | Veri gelene kadar bekler | Hemen döner |
| Dönüş değeri (veri yok) | Sonsuza kadar bloklanır | `-1`, `errno = EAGAIN` |
| Thread ihtiyacı | Her istemci için ayrı thread | Tek thread yeter |
| CPU kullanımı | Thread uyur (idle) | Event loop döner |
| Kullanım durumu | Basit, az bağlantı | Yüksek eşzamanlılık |

Bu projede tüm soketler `fcntl(fd, F_SETFL, flags | O_NONBLOCK)` ile non-blocking moda alınmaktadır.

---

## Thread ve Mutex Kullanımı

Sunucuda **iki thread** çalışır:

1. **Ana thread** → Tüm network işlemlerini yapar (epoll event loop)
2. **Logger thread** → Log mesajlarını kuyruğundan alıp dosyaya/ekrana yazar

Bu sayede log yazma işlemi ana thread'i yavaşlatmaz.

```c
// Ana thread: kuyruğa ekle
pthread_mutex_lock(&logger->mutex);
logger->tail->next = node;
pthread_cond_signal(&logger->cond);   // logger thread'ini uyandır
pthread_mutex_unlock(&logger->mutex);

// Logger thread: kuyruktan al
pthread_mutex_lock(&logger->mutex);
while (logger->head == NULL && logger->running)
    pthread_cond_wait(&logger->cond, &logger->mutex);
LogNode *node = logger->head;
pthread_mutex_unlock(&logger->mutex);
```

---

## Loglama Sistemi

- Loglar hem **ekrana** hem de **`server.log`** dosyasına yazılır
- Log seviyeleri: `INFO`, `WARN`, `ERROR`, `DEBUG`
- Zaman damgası her satırda bulunur
- Thread-safe: mutex korumalı kuyruk yapısı

```
[2026-05-29 22:51:29] [INFO ] Yeni bağlantı: 127.0.0.1:33962 (kullanici1) | Toplam: 1
[2026-05-29 22:51:29] [INFO ] İsim belirlendi: Ahmet (kullanici1)
[2026-05-29 22:51:35] [DEBUG] Mesaj: Ahmet (kullanici1) -> "merhaba"
[2026-05-29 22:51:40] [INFO ] İstemci ayrıldı: 127.0.0.1:33962 (Ahmet / kullanici1)
```

---

## Çalıştırma Adımları

### Gereksinimler (Ubuntu 22.04)

```bash
sudo apt update
sudo apt install gcc make netcat-openbsd
```

### Derleme

```bash
make
```

### Çalıştırma

```bash
./chat_server
```

### Temizleme

```bash
make clean
```

---

## Testler

### Tek İstemci (Netcat ile)

```bash
# Terminal 1 - sunucu
./chat_server

# Terminal 2 - istemci
nc 127.0.0.1 8080
# Bağlanınca kullanıcı adı istenir, yazıp Enter'a bas
```

### Çoklu İstemci (Manuel)

```bash
# Terminal 2
nc 127.0.0.1 8080

# Terminal 3
nc 127.0.0.1 8080

# Her birinde kullanıcı adı gir, herhangi birinden mesaj yaz — diğerleri görsün
```

### Otomatik 10 İstemci Testi

```bash
# Sunucu çalışırken ayrı terminalde:
bash test_clients.sh
```

---

## Performans Değerlendirmesi

Test ortamı: Ubuntu 22.04, VirtualBox (2 CPU, 2GB RAM), localhost bağlantı.

| İstemci Sayısı | Gecikme | CPU | Yorum |
|---|---|---|---|
| 1 | ~0ms | <%1 | Sorunsuz, epoll avantajı bu senaryoda belirgin değil |
| 5 | <1ms | <%2 | 1 thread 5 soketi eşzamanlı yönetiyor |
| 10 | <5ms | <%5 | Broadcast stabil, tüm istemcilere sorunsuz dağıtım |

epoll tabanlı bu mimari teorik olarak binlerce eşzamanlı bağlantıyı yönetebilir. Kod `MAX_CLIENTS=64` olarak ayarlanmıştır.

---

## Karşılaşılan Problemler

1. **"Address already in use" hatası:** Sunucu düzgün kapanmadan yeniden başlatılınca bu hata alınıyor. `SO_REUSEADDR` ile çözüldü.

2. **SIGPIPE çökmesi:** Bağlantısı kopan bir istemciye `write()` yapılınca program crash oluyordu. `signal(SIGPIPE, SIG_IGN)` ile yoksayıldı.

3. **epoll_wait'den çıkış:** `running = 0` yapınca event loop'un durması için 500ms timeout eklendi.

4. **Log kuyruğu race condition:** Başlangıçta mutex olmadan test edildi, zaman zaman log satırları karışıyordu. `pthread_mutex` + `pthread_cond` ile düzeltildi.

5. **Client dizisi yönetimi:** İstemci ayrılınca diziyi sıkıştırmak için son elemanı o pozisyona kopyalama yöntemi kullanıldı.
