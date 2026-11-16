# Firmware Pergelangan (ESP32-S3 AMOLED 1.8")

Firmware untuk perangkat pergelangan tangan: mengukur BPM & SpO2 (MAX30102), menampilkan status dan alarm dari helm, tombol SOS, dan konfirmasi "Saya OK" saat jatuh. Perangkat ini **hanya** berkomunikasi dengan helm-nya lewat ESP-NOW.

Spesifikasi: [docs/01-spesifikasi-sistem.md](../../docs/01-spesifikasi-sistem.md) · Wiring: [docs/02-wiring.md](../../docs/02-wiring.md)

## Struktur file

| File | Isi |
|---|---|
| `wrist.ino` | setup, loop utama, perintah serial |
| `config.h` | **pengaturan**: MAC helm, kunci ESP-NOW, pin, kecerahan, ambang vital |
| `protocol.h` | format paket ESP-NOW. **Harus identik** dengan `firmware/helmet/protocol.h` |
| `wrist_state.h` | state perangkat |
| `board.*` | driver internal board: I2C, IO expander, layar, touch, IMU, PMU (baterai) |
| `vitals.*` | MAX30102 + algoritma Maxim + validasi "tangan diam" dari IMU |
| `link.*` | ESP-NOW: cari channel helm, heartbeat, vital, SOS, "Saya OK" |
| `ui.*` | tampilan: halaman utama, overlay alarm, layar konfirmasi jatuh, tombol SOS |
| `src/fonts/` | font dari Adafruit GFX Library (lisensi BSD) |

## Persiapan Arduino IDE

**Board:** ESP32 Arduino core **3.3.x** (diuji compile dengan 3.3.12) → pilih **Waveshare ESP32-S3-Touch-AMOLED-1.8**.

| Menu Tools | Nilai |
|---|---|
| PSRAM | **Enabled** (wajib, framebuffer layar ±330 KB di PSRAM) |
| USB CDC On Boot | Enabled (agar Serial Monitor jalan lewat USB-C) |
| Partition Scheme | 16M Flash (3MB APP/9.9MB FATFS) (default) |

**Library** (Library Manager):

| Library | Versi teruji |
|---|---|
| GFX Library for Arduino (moononournation) | 1.6.9 |
| SparkFun MAX3010x Pulse and Proximity Sensor Library | 1.1.2 |

Touch, IMU, PMU, dan IO expander dibaca langsung lewat register I2C, jadi tidak perlu library tambahan.

## Langkah pertama (pairing dengan helm)

1. Upload firmware ini, lalu buka Serial Monitor (115200). Catat baris `MAC pergelangan ...`.
2. Isi `WRIST_MAC` di `firmware/helmet/config.h` dengan MAC tersebut, lalu upload ulang firmware helm.
3. Isi `HELMET_MAC` di `config.h` firmware ini dengan MAC helm (dari Serial Monitor helm).
4. Pastikan `ESPNOW_PMK` dan `ESPNOW_LMK` sama persis di kedua firmware, lalu upload ulang.
5. Saat menyala, jam mencari helm di channel 1–13. Setelah terhubung, titik di kiri atas berubah hijau dan muncul `HELM chX`.

## Tampilan

| Layar | Kapan muncul | Interaksi |
|---|---|---|
| **Utama** | normal | BPM, SpO2, status pengukuran, suhu/gas/baterai/GPS/server dari helm, jumlah alarm aktif |
| **Tombol SOS** | di bawah layar utama | **tekan-tahan 3 detik**, bar merah terisi. Dikirim ulang sampai helm mengonfirmasi |
| **Overlay alarm** | helm mengirim alarm aktif | warna sesuai tingkat (merah kritis, oranye tinggi, kuning sedang, biru rendah) dengan saran tindakan. Ketuk **OK** untuk menutup (hanya di jam; alarm di Control Room tetap aktif) |
| **Konfirmasi jatuh** | helm mendeteksi jatuh | hitung mundur 15 detik + tombol besar **SAYA OK**. Jika tidak ditekan, jatuh dikonfirmasi ke Control Room |

Layar meredup setelah 20 detik tanpa sentuhan dan menyala penuh lagi saat disentuh atau saat ada alarm tingkat tinggi/kritis.

## Pengukuran vital

- MAX30102: 25 sampel/detik, jendela 4 detik, dihitung ulang tiap detik dengan algoritma Maxim (dari library SparkFun).
- Nilai **valid** hanya jika sensor menempel kulit (IR ≥ `SKIN_CONTACT_IR_MIN`) **dan** tangan diam selama jendela pengukuran (dari IMU QMI8658 onboard).
- Hasil dihaluskan dengan median 5 pembacaan terakhir.
- Helm hanya memicu alarm `HR_ABNORMAL` / `SPO2_LOW` dari pembacaan yang valid.

Jika di kulit pekerja sinyal terlalu lemah (sering "Sensor tidak menempel"), naikkan `MAX30102_LED_POWER` atau turunkan `SKIN_CONTACT_IR_MIN`. Nilai IR aktual bisa dilihat dengan perintah `info`.

## Perintah Serial Monitor

| Perintah | Fungsi |
|---|---|
| `info` | status link, vital, nilai IR, baterai, revisi board |
| `sos` | uji kirim SOS |

## Yang belum diuji

Firmware ini **baru diverifikasi compile**. Belum diuji di board asli. Yang perlu dicek di hardware:
- revisi board terdeteksi benar, dan layar serta touch berfungsi. Jika koordinat touch terbalik atau tergeser, laporkan supaya bisa dikoreksi.
- MAX30102 terbaca di bus I2C (alamat 0x57)
- akurasi BPM/SpO2 di pergelangan, dibanding oximeter jari
- ambang "tangan diam" (`STILL_DEVIATION_G`)
- pairing dan ESP-NOW dengan helm, termasuk SOS dan alur "Saya OK"
- pembacaan persentase baterai dari AXP2101
