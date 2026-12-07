# Project Goal

Tujuan utama adalah mengadaptasi fondasi port Android Octopath Traveler II menjadi port Android yang stabil untuk
Story of Seasons: Friends of Mineral Town (SoS: FoMT).

Source code dan konfigurasi `games/octopath2` adalah fondasi teknis donor saat ini; identitas target proyek adalah SoS:
FoMT, bukan Octopath Traveler II.

# Priorities

1. Game berhasil boot dan masuk gameplay.
2. Rendering grafis benar, tanpa tekstur rusak atau artefak.
3. Stabilitas: hindari crash, OOM, dan penggunaan memori berlebihan.
4. Performa lancar sesuai kemampuan perangkat.
5. Pertahankan kompatibilitas dengan perangkat Android kelas rendah.

# Development Rules

- Selidiki penyebab masalah sebelum mengubah kode.
- Jangan melakukan optimasi tanpa alasan teknis yang jelas.
- Hindari perubahan luas jika perbaikan kecil sudah cukup.
- Pertahankan jalur normal yang sudah bekerja.
- Jalankan test dan build yang relevan setelah perubahan.
- Jangan mengklaim masalah selesai sebelum ada bukti pengujian.

# Workflow

- Jangan commit atau push tanpa instruksi eksplisit.
- Jangan mengubah file yang tidak relevan.
- Untuk perubahan kode yang memerlukan persetujuan, tunggu persetujuan pengguna.
- Setelah pekerjaan selesai, perbarui "/storage/emulated/0/Download/upload-ring-review.txt".
- Catat hanya informasi baru atau perubahan status, jangan duplikasi catatan lama.
- Jangan tampilkan seluruh isi laporan di terminal.
