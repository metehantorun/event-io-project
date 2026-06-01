#!/bin/bash
# 10 istemciyi otomatik olarak başlatıp mesaj gönderen test scripti

SERVER_HOST="127.0.0.1"
SERVER_PORT="8080"
CLIENT_COUNT=10
PIDS=()

echo "========================================"
echo " Chat Server - 10 İstemci Testi"
echo "========================================"
echo "Sunucu: $SERVER_HOST:$SERVER_PORT"
echo "İstemci sayısı: $CLIENT_COUNT"
echo ""

# Sunucu çalışıyor mu kontrol et (TCP bağlantısı açmadan port kontrolü)
if ! bash -c "echo >/dev/tcp/$SERVER_HOST/$SERVER_PORT" 2>/dev/null; then
    echo "[HATA] Sunucu $SERVER_HOST:$SERVER_PORT adresinde çalışmıyor!"
    echo "Önce sunucuyu başlatın: ./chat_server"
    exit 1
fi

echo "[*] Sunucu bulundu. $CLIENT_COUNT istemci bağlanıyor..."
echo ""

# Her istemci için ayrı bir nc bağlantısı aç
for i in $(seq 1 $CLIENT_COUNT); do
    (
        # Her istemci 0.5s arayla bağlansın - loglar karışmasın
        sleep "$(echo "$i * 0.5 - 0.5" | bc)"

        # Önce kullanıcı adı gönder (sunucu ilk satırı ad olarak kabul eder)
        # Sonra 5 mesaj gönder, her biri arasında 1 saniye bekleme
        {
            echo "TestIstemci$i"
            sleep 0.2
            for j in $(seq 1 5); do
                echo "Mesaj $j - Istemci $i burada! ($(date +%H:%M:%S))"
                sleep 1
            done
            # Biraz daha bekle ki diğer mesajları alsın
            sleep 2
        } | timeout 10 nc "$SERVER_HOST" "$SERVER_PORT" > /tmp/client_${i}_output.txt 2>&1

    ) &
    PIDS+=($!)
    echo "[*] İstemci $i başlatıldı (PID: ${PIDS[-1]})"
done

echo ""
echo "[*] Tüm $CLIENT_COUNT istemci bağlandı. Mesajlar gönderiliyor..."
echo "[*] Test süresi ~5 saniye"
echo ""

# Tüm child processlerin bitmesini bekle
for pid in "${PIDS[@]}"; do
    wait "$pid"
done

echo "[*] Test tamamlandı!"
echo ""
echo "--- İstemci çıktıları ---"
for i in $(seq 1 $CLIENT_COUNT); do
    output_file="/tmp/client_${i}_output.txt"
    if [ -f "$output_file" ]; then
        line_count=$(wc -l < "$output_file")
        echo "İstemci $i: $line_count satır alındı"
    fi
done

echo ""
echo "[*] Sunucu log dosyasını kontrol edin: server.log"
echo "[*] Toplam kayıtlar için: wc -l server.log"

# Geçici dosyaları temizle
rm -f /tmp/client_*_output.txt
