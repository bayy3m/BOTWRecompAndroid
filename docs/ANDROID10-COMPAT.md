# BOTWRecompAndroid di Android 10 (API 29) — laporan audit dan perubahan

Target: Black Shark 2 (Snapdragon 855+, Adreno 640, arm64-v8a, Android 10, API 29).

## 1. Status, dengan jujur

| | Status |
|---|---|
| Audit statis seluruh sumber (Java, C/C++/Obj-C++, Gradle, CMake, skrip build, manifest) | **Selesai** (rincian di bagian 2) |
| Perubahan kode, manifest, skrip build, workflow GitHub Actions | **Selesai** |
| Pengujian logika alat bantu baru (pemeriksa simbol, langkah "apply ZIP") di mesin saya | **Lulus** (bagian 6) |
| **Build APK** | **Berhasil di GitHub Actions** (run pertama, dari nol): dependensi native, `libmain.so` (`--target=aarch64-none-linux-android29`), dan kedua APK (±99 MB) selesai tanpa galat kompilasi/linker. Saya sendiri tidak bisa menjalankan build di sandbox saya (tanpa NDK/Gradle/internet); buktinya dari log run Anda. |
| **Menjalankan di perangkat** (instal, grafis, audio, input, save, loading) | **Belum diuji oleh siapa pun.** Saya tidak punya Black Shark 2. |

Build yang berhasil **bukan** bukti bahwa aplikasi berjalan di Android 10, jadi laporan ini tidak menyatakan aplikasi
"kompatibel dengan Android 10". Yang bisa dinyatakan: semua penyebab yang bisa ditemukan secara statis (instal diblokir,
crash saat dibuka, fitur yang diam-diam mati, akses penyimpanan) sudah diperbaiki, APK berhasil dibangun, dan workflow CI
menambah pemeriksaan otomatis atas simbol native dan API Java (hasilnya dilaporkan di ringkasan run). Bagian 7 mencantumkan keterbatasan yang tidak bisa diselesaikan
lewat kode.

## 2. Cakupan audit

Diperiksa (ZIP asli: 803 berkas reguler, 22,2 MiB): 15 berkas Java (4.937 baris), 6 skrip Gradle `.kts`, 149 `.c` + 52 `.cpp` + 18 `.mm`
+ 124 `.h` + 68 `.inc` (≈263 ribu baris native), 39 skrip shell, 41 skrip Python, 2 `.cmake`, 17 `.xml`
(manifest dan resource), dokumentasi `docs/`.

Catatan fakta tentang repositori:
- **Tidak ada kode Kotlin aplikasi.** Satu-satunya `.kt` adalah contoh bawaan ImGui (`third_party/imgui/examples/...`)
  yang tidak ikut build. "Kotlin" hanya muncul sebagai Gradle Kotlin DSL (`*.gradle.kts`).
- **Tidak ada workflow GitHub Actions** di ZIP: `.github/` hanya berisi `FUNDING.yml` dan `donation-goal.json`.
- **`third_party/libadrenotools` kosong** di ZIP. Itu submodule git (`.gitmodules`), dan "Download ZIP" GitHub tidak
  menyertakan isi submodule. Isinya tidak bisa saya audit.
- `gradlew` dan skrip `.sh` di ZIP tidak punya bit eksekusi.
- `android/probe` adalah proyek Gradle diagnostik terpisah (`minSdk = 31`), tidak terhubung ke build aplikasi, tidak diubah.

## 3. Temuan dan perbaikan

| # | Tingkat | Temuan | Perbaikan |
|---|---|---|---|
| 1 | **Memblokir instal** | `minSdk = 30` di `app/build.gradle.kts`: Android 10 menolak memasang APK. | `minSdk = 29`. `targetSdk` dan `compileSdk` tetap 36. |
| 2 | **Crash saat dibuka** | `onCreate()` memanggil `lastExit()` yang memakai `ActivityManager.getHistoricalProcessExitReasons` / `ApplicationExitInfo` (**API 30**). Di API 29 metode itu tidak ada di framework, sehingga ART melempar `NoSuchMethodError` saat baris itu dieksekusi. Itu `Error`, bukan `Exception`, jadi lolos dari `catch (Exception)` dan menjatuhkan `onCreate`. | Dijaga `SDK_INT >= 30` (di bawahnya mengembalikan `""` = tidak diketahui), `catch` jadi `Throwable`. |
| 3 | Fitur mati diam-diam | `reportDeviceStats()` (dipanggil tiap detik) memanggil `PowerManager.getThermalHeadroom` (**API 30**) di dalam `try/catch (Throwable)`. Di API 29 seluruh laporan suhu/baterai/termal ke sisi native tidak pernah terkirim (dan log penuh peringatan tiap detik). | `getThermalHeadroom` hanya di API ≥ 30; di bawahnya `-1` (= "tidak diketahui", sudah ditangani sisi native). `getCurrentThermalStatus` (API 29) tetap dipakai. |
| 4 | Fitur mati diam-diam | `maxRefreshRate()` memakai `Context.getDisplay()` (**API 30**); gagal di API 29 dan mengembalikan 0. | API ≥ 30 tetap `getDisplay()`; di bawahnya `getWindowManager().getDefaultDisplay()` (layar yang sama). |
| 5 | Fungsi salah | `allFilesAccess()` mengembalikan `true` untuk API < 30 tanpa memeriksa izin apa pun, dan `pickGameFolderInPlace()` / `importModInPlace()` melewati pemeriksaan izin. Di Android 10 (scoped storage) membaca folder lain lewat jalur akan ditolak (`EACCES`), sehingga mode "Use them in place" dan mod "in place" gagal di file pertama. | Manifest: `READ_EXTERNAL_STORAGE` (`maxSdkVersion="29"`) dan `requestLegacyExternalStorage="true"`. Java: di API 29 `allFilesAccess()` memeriksa izin itu; `openAllFilesAccess()` meminta izin lewat dialog sistem (atau membuka halaman pengaturan aplikasi setelah "Don't ask again"); kedua jalur "in place" memintanya lebih dulu. Android 11+ tidak berubah. |
| 6 | Risiko muat | Semua library native dependensi (SDL3, shaderc, Opus, FFmpeg, unicorn, pembangun kode game, `build_gamelib.sh`) dikompilasi terhadap stub **API 30** (`API=30`, `android-30`). Menurunkan `minSdk` saja tidak mengubahnya: library itu bisa mengimpor fungsi libc/NDK yang tidak ada di Android 10, dan `dlopen` gagal ("cannot locate symbol"). | Semua jadi `API=29` / `android-29` (5 skrip). `libmain.so` dan libadrenotools mengikuti `minSdk` lewat AGP. Ditambah pemeriksa simbol (bagian 4). |
| 7 | Filter perangkat | `uses-feature android.hardware.vulkan.version 0x403000 required="true"`. Driver sistem Adreno 640 di Android 10 umumnya hanya Vulkan 1.1; driver yang dipakai game dipilih pemain (Turnip, lewat adrenotools). | `required="false"` (versi tetap dideklarasikan). Aplikasi sendiri tetap melaporkan driver yang tidak cukup (`device.c`). |
| 8 | Build | Tidak ada workflow CI. Submodule kosong. `gradlew` tidak executable. | Workflow baru `android-build.yml` (bagian 5). |
| 9 | Jebakan data | Tanpa keystore tetap, tiap build CI membuat kunci debug baru; APK berikutnya tidak bisa menimpa yang terpasang, dan meng-uninstall **menghapus** `Android/data/<paket>/files` (termasuk salinan data game ±16 GB). | Workflow mendukung kunci tetap dari Secrets, dan cadangannya: kunci debug disimpan di cache Actions. Lihat bagian 8. |

### Yang diperiksa dan **tidak** perlu diubah

- **Native memakai `dlsym` untuk semua API baru**: `APerformanceHint_*` (API 33/35), `ANativeWindow_setFrameRate`
  (API 30). Bila tidak ada, fitur dimatikan tanpa crash (`runtime/platform/android.c`). Grep atas `memfd_create`,
  `pthread_cond_clockwait`, `renameat2`, `statx`, `copy_file_range`, `qsort_r`, `AThermal_*`, `ASurfaceControl`, dll.
  tidak menemukan impor langsung.
- Fungsi libc/NDK lain yang dipakai semuanya ≤ API 29: `posix_spawn` (28), `sched_getcpu` (29), `getifaddrs` (24),
  `pthread_setname_np` (26), `getrandom` (28), `pthread_condattr_setclock` (21), `gettid`.
- **Kernel lama (Snapdragon 855 umumnya kernel 4.14; belum saya konfirmasi untuk unit Anda)**: `MAP_FIXED_NOREPLACE` (kernel ≥ 4.17) dipakai di `guest_window.c`, tetapi hasil mmap
  diverifikasi (`p != alamat` → `munmap`), jadi flag yang diabaikan kernel lama tidak berbahaya.
- Kode game yang dihasilkan di perangkat dikompilasi Zig dengan target `aarch64-linux-musl -nostdlib`: tidak bergantung
  API bionic. Python dari python.org (build Android resmi; API minimumnya di bawah 29).
- Java lain: `PixelCopy` (24), `AudioRecord.registerAudioRecordingCallback` dan `AudioRecordingConfiguration.isClientSilenced`
  (keduanya API 29), `WIFI_MODE_FULL_LOW_LATENCY` (dijaga ≥ 29), `VibratorManager` (dijaga ≥ 31), `DocumentsProvider`
  (21–26), `Files.isSymbolicLink` (26). `BuildService`: `startForeground(..., DATA_SYNC)` untuk ≥ 29 dan manifest
  mendeklarasikan `dataSync`; `GameKeepAlive`: tipe `specialUse` hanya ≥ 34, di bawahnya tipe dari manifest.
- Elemen manifest yang tidak dikenal API 29 (`<property>`, `localeConfig`, `enableOnBackInvokedCallback`, izin
  `FOREGROUND_SERVICE_*` / `MANAGE_EXTERNAL_STORAGE` / `POST_NOTIFICATIONS`) menurut perilaku parser manifest Android
  diabaikan oleh platform lama, bukan error. Ini dari pengetahuan saya tentang Android, belum saya amati di perangkat.
- Teks UI native yang menyebut "all files" sengaja **tidak** diubah: teks itu adalah kunci tabel terjemahan di 11
  bahasa (`i18n_*.inc`); mengubahnya akan menghapus terjemahan. Pesan khusus Android 10 ada di string Java baru.

## 4. Penjaga otomatis yang ditambahkan

1. **`android/tools/check_api_compat.sh`** — untuk setiap `.so` di APK: semua simbol dinamis yang dibutuhkan harus
   didefinisikan oleh stub NDK **API 29** (libc, libm, libdl, liblog, libandroid, libvulkan, ...) atau library lain
   di APK yang sama, dan setiap `DT_NEEDED` harus ada. Simbol weak dilewati. Tidak menjalankan apa pun; tidak melihat
   `dlsym` runtime. Allowlist: `android/tools/api_compat_allow.txt` (kosong; isi hanya setelah dipastikan).
2. **`lintStandardRelease`** dengan hanya pemeriksaan `NewApi` (panggilan API di atas 29 tanpa penjaga `SDK_INT`),
   dikonfigurasi di blok `lint {}` pada `app/build.gradle.kts`. Tidak memengaruhi `assembleRelease`.
3. Pemeriksaan manifest APK (`aapt2 dump badging`): `sdkVersion:'29'`, hanya `arm64-v8a`, dan nama paket kedua varian.

## 5. Build dan GitHub Actions

`.github/workflows/android-build.yml` (dijalankan manual lewat **Run workflow**):

1. checkout + submodule (libadrenotools; bila kosong, di-clone dari `bylaws/libadrenotools` dan commit-nya dicatat);
2. (opsional) menerapkan `code-android10*.zip` yang diunggah ke root repo, lalu commit tanpa `.github/workflows/`;
3. JDK 17, Android SDK (platform 36, build-tools 36.0.0), CMake 3.30.4, NDK 30.0.16248370 (sama dengan yang di-pin repo;
   bila `sdkmanager` tidak punya NDK, diunduh dari dl.google.com);
4. dependensi native `android/deps/*.sh` dengan **API 29** (di-cache; disimpan segera setelah selesai);
5. `gradlew assembleRelease` → **kedua varian**: `standard` (`com.botwrecomp.android`) dan `antutu`
   (`com.antutu.ABenchMark`); blok `productFlavors` **tidak diubah**;
6. pemeriksaan manifest, simbol API 29, dan lint `NewApi`;
7. artefak `BOTWRecompAndroid-apks` (dan opsional rilis pra-rilis), laporan di artefak `build-reports`.

Urutan penting: **APK diunggah (dan dirilis bila diminta) segera setelah dikumpulkan, sebelum pemeriksaan apa pun**, supaya
pemeriksaan yang bermasalah tidak pernah menahan APK. Pemeriksaan manifest membaca minSdk lewat `apkanalyzer` (cadangan:
`aapt2 dump xmltree`); bila formatnya tidak terbaca hasilnya peringatan, bukan kegagalan.

Input run: `apply_zip` (default aktif; tanpa ZIP di root repo langkahnya tidak melakukan apa-apa), `strict_api_check`
(default **mati**: temuan simbol dilaporkan di ringkasan; nyalakan agar run menjadi merah), `publish_release` (default mati).

Terbukti di run pertama: `cmake;3.30.4` dan NDK `30.0.16248370` tersedia, `third_party/libadrenotools` terisi (commit
`8fae8ce`), langkah "apply ZIP" meng-commit dan mendorong ke fork, aksi `@v4` berjalan. Belum terbukti: langkah simbol
API 29 dan lint `NewApi` (run pertama berhenti sebelum keduanya; lihat bagian 6).

## 6. Yang saya jalankan dan hasilnya

| Pemeriksaan | Hasil |
|---|---|
| `bash -n` semua skrip yang diubah/ditambah (5 skrip deps, `check_api_compat.sh`) | lulus |
| `xmllint` manifest | well-formed |
| Parse YAML workflow (PyYAML) | valid, 23 langkah |
| `javac` (parse saja, tanpa `android.jar`) atas `BOTWRecompAndroidActivity.java`: tidak ada galat sintaks; hanya galat resolusi simbol yang juga ada pada berkas asli | lulus (**bukan** kompilasi penuh) |
| `check_api_compat.sh` dengan library buatan di host (`nm`/`readelf` GNU): lulus, simbol hilang, simbol weak, `NEEDED` hilang, allowlist (termasuk allowlist salah-nama yang tidak boleh menyembunyikan galat), input APK/folder/berkas, stub tidak ada, allowlist bawaan | 9 skenario sesuai harapan. **Belum diuji dengan `llvm-nm` NDK** |
| Langkah "apply ZIP" dengan repo git lokal: ZIP di root, ZIP berpembungkus folder, ZIP keliru (harus gagal), tanpa ZIP, push ditolak (harus hanya peringatan) | 5 skenario sesuai harapan; `.github/workflows/` tidak tertimpa |
| Kecocokan format `keystore.properties` dengan yang dibaca `build.gradle.kts` | cocok |
| Langkah "Check the manifests" versi kedua dengan `apkanalyzer`/`aapt2` tiruan: minSdk benar/salah, format desimal dan heksa, tak terbaca (harus hanya peringatan), ABI ekstra, paket salah | 7 skenario sesuai harapan (satu skenario awal salah spesifikasi di harness saya; hasil program benar) |
| Semua berkas yang dirujuk Gradle/CMake ada di ZIP | ada |

**Tidak dijalankan di sandbox saya** (tidak mungkin): kompilasi Java/native, Gradle, lint, build dependensi, dan apa pun
di perangkat. Kompilasi dan Gradle dibuktikan oleh run GitHub Actions; apa pun di perangkat belum.

### Run GitHub Actions pertama (log dari pengguna)

- **Berhasil:** checkout, apply ZIP (commit + push ke fork), libadrenotools, JDK/SDK/NDK/CMake, dependensi native dari nol
  (Opus, SDL3, shaderc, FFmpeg, Python, Zig, ...; ±6 menit), `gradlew assembleRelease` (`BUILD SUCCESSFUL in 2m 39s`),
  kedua APK terkumpul (±99 MB masing-masing), manifest memuat `READ_EXTERNAL_STORAGE maxSdkVersion=29`, Vulkan
  `not-required`, dan hanya `arm64-v8a`. Seluruh job ±10 menit (perkiraan awal saya "1–2 jam" terlalu pesimis).
  Tidak ada baris `undefined symbol` atau galat linker di log.
- **Gagal, dan itu kesalahan saya, bukan APK:** langkah "Check the manifests" versi pertama mencari baris `sdkVersion:'29'`
  di keluaran `aapt2 dump badging`, format yang saya asumsikan tanpa pernah melihatnya. Baris itu tidak muncul, jadi
  langkah gagal, dan karena unggah APK saat itu berada **setelahnya**, APK yang sudah jadi tidak terunggah. Perbaikan:
  unggah dipindah ke sebelum pemeriksaan, pembacaan minSdk memakai `apkanalyzer`, dan format yang tak terbaca hanya
  jadi peringatan.
- Tidak diketahui: langkah simbol API 29 dan lint `NewApi` belum sempat berjalan. Log tidak menunjukkan peringatan
  "unguarded availability" dari kompiler, tetapi AGP memang tidak mencetak keluaran kompilasi native secara default,
  jadi itu bukan bukti.

## 7. Keterbatasan dan risiko terbuka (tidak bisa diselesaikan lewat kode)

1. **GPU/driver Vulkan.** Renderer meminta Vulkan 1.3, atau 1.1/1.2 plus ekstensi tertentu (`runtime/nvn/vulkan/device.c`).
   Driver stok Adreno 640 di Android 10 kemungkinan besar tidak memenuhinya, sehingga Anda hampir pasti butuh paket
   **driver Turnip** (zip adrenotools; **Settings > Files > Vulkan driver**, atau tekan lama ikon aplikasi → *Choose
   driver*). Apakah build Turnip yang Anda pilih berjalan di Android 10, tidak bisa saya pastikan. Jalur adrenotools di
   Android 10 bergantung pada kode libadrenotools yang tidak ada di ZIP; saya tidak mengubah parameternya karena tanpa
   sumbernya itu tebakan.
2. **Performa tidak diukur.** README menyebut aplikasi ini "diuji terutama di satu ponsel: POCO F7 Ultra (Adreno 830)",
   dan ada dokumen optimasi khusus Adreno 750 (`docs/OTIMIZACOES-ADRENO750-2026-11.md`). Adreno 640 jauh lebih tua; tidak ada
   angka fps untuknya di dokumentasi yang saya baca, dan saya tidak membuat angka. Tidak ada pengaturan grafis/performa yang saya ubah.
3. **Akses penyimpanan di Android 10.** `requestLegacyExternalStorage` dengan `targetSdk 36` di perangkat Android 10:
   menurut dokumentasi Android flag itu tetap berlaku di Android 10, tetapi belum saya lihat berjalan. Bila tidak
   berlaku, mode "Use them in place" gagal dengan pesan yang jelas dan mode default **Copy them** (SAF) tetap bekerja.
   Pencarian otomatis `Lossless.dll` di `Download/`, `LSFG/`, `Documents/Emulation/bios/` juga butuh izin baca itu;
   gunakan tombol Import (SAF) bila tidak ketemu.
4. **Mode "Recompiled"** menjalankan Zig (statik) dan Python di perangkat dari `nativeLibraryDir`. Eksekusi dari folder itu
   diharapkan diizinkan di Android 10 (dokumen port memakainya sejak awal), tetapi kebijakan seccomp/SELinux Android 10
   tidak bisa saya verifikasi di sini. Mode **Native (experimental)** melewati langkah itu.
5. **Hasil CI belum diketahui.** Pemeriksaan simbol dan lint `NewApi` bisa menemukan sesuatu yang lolos dari grep saya.
   Bila `strict_api_check` gagal, hasilnya di artefak `build-reports`; itu informasi, bukan kesalahan workflow.
6. **Tidak diaudit**: isi libadrenotools; BouncyCastle (`bctls`, DTLS suara co-op) sampai ke tingkat library; Java glue SDL3
   (hanya lewat lint di CI); `android/probe`.
7. APK dari workflow ditandatangani kunci debug/rilis **Anda**, bukan kunci proyek asli, jadi tidak bisa menimpa instalasi dari
   rilis resmi proyek (tanda tangan berbeda; Android meminta uninstall dulu, yang menghapus data aplikasi).

## 8. Mengunggah ke fork GitHub dan menjalankan Actions

GitHub **tidak mengekstrak ZIP** yang diunggah lewat web, dan unggah web dibatasi ±100 berkas per commit dan 25 MiB per
berkas. Jalur di bawah dibuat agar cukup dari HP.

### A. Dari HP saja (tanpa PC)

1. Di github.com buka repo asli → **Fork** → buat fork. Buka tab **Actions** fork Anda dan aktifkan workflow
   (fork menonaktifkannya secara default).
2. Ekstrak `code-android10.zip` di HP (aplikasi file manager; aktifkan "tampilkan file tersembunyi" karena `.github`
   diawali titik). Buka `.github/workflows/android-build.yml` dan salin seluruh isinya.
3. Di fork (browser, gunakan "Situs desktop" bila perlu): **Add file → Create new file**, isi nama
   `.github/workflows/android-build.yml`, tempel isinya, **Commit**.
4. **Add file → Upload files** → pilih **`code-android10.zip` yang asli (jangan yang sudah diekstrak)** → **Commit**.
   (Bila browser menolak karena ukuran > 25 MiB, pakai jalur B atau unggah `code-android10-changed-files.zip` yang
   kecil: workflow menerima nama `code-android10*.zip`.)
5. **Actions → "Android build (Android 10+, API 29)" → Run workflow**. Biarkan *Apply the uploaded ZIP* aktif. Langkah itu
   mengekstrak ZIP ke repo, meng-commit (tanpa `.github/workflows/`), lalu membangun. ZIP-nya tetap tersimpan di
   riwayat git (ukuran repo bertambah ±23 MB).
6. Build dari nol sekitar 10 menit pada run pertama Anda; dependensi native sudah di-cache untuk run berikutnya.
7. Selesai → buka run → **Artifacts → `BOTWRecompAndroid-apks`** (zip berisi
   `BOTWRecompAndroid-standard-android10.apk` dan `BOTWRecompAndroid-antutu-android10.apk`) → ekstrak → pasang
   (izinkan "pasang dari sumber ini"). Atau aktifkan input *publish_release* agar APK langsung ada di tab Releases.

### B. Dengan git (PC, atau Termux di HP)

```
git clone https://github.com/<akun-anda>/BOTWRecompAndroid --recursive
cd BOTWRecompAndroid
unzip -o /path/ke/code-android10.zip      # menimpa berkas, menambah .github/ dan android/tools/
git add -A && git commit -m "Android 10 (API 29)" && git push
```
Lalu **Actions → Run workflow**, matikan *Apply the uploaded ZIP*.

### Kunci tanda tangan (disarankan sebelum menyimpan data game)

Tanpa Secrets, kunci debug dibuat sekali dan disimpan di cache Actions; cache yang tidak dipakai 7 hari bisa dihapus
GitHub, dan APK berikutnya akan bertanda tangan lain. Android lalu menolak menimpa dan meminta uninstall, yang **menghapus
data aplikasi, termasuk salinan data game**. Untuk kunci tetap, buat keystore sekali dan isi Secrets
`ANDROID_KEYSTORE_BASE64`, `ANDROID_KEYSTORE_PASSWORD`, `ANDROID_KEY_ALIAS`, `ANDROID_KEY_PASSWORD`
(Settings → Secrets and variables → Actions). Atau pakai mode **Use them in place** dan simpan folder game di luar aplikasi.

### Bila ada langkah yang gagal

| Langkah | Arti |
|---|---|
| Apply the uploaded ZIP | ZIP bukan repo ini, atau tidak ada `android/botwrecompandroid/app/build.gradle.kts` di dalamnya (tanpa ZIP di root repo, langkah ini dilewati dan repo dibangun apa adanya) |
| libadrenotools | gagal clone; periksa koneksi/URL, atau submodule fork rusak |
| Android SDK, NDK and CMake | `sdkmanager` tidak punya `cmake;3.30.4`/NDK; log mencetak daftar yang tersedia |
| Native dependencies / FFmpeg / game code builder | log skrip `android/deps/*.sh` (unduh sumber, checksum, kompilasi) |
| Build both APKs | galat Gradle/CMake; cari baris `error:` pertama |
| Native symbols against the API 29 stubs | ada library yang butuh simbol yang tidak ada di API 29: nama simbol dan library tercetak. Bisa temuan nyata, atau simbol yang diselesaikan di luar stub NDK (mis. library hook adrenotools); periksa namanya sebelum menambah allowlist. Run hanya menjadi merah bila `strict_api_check` dinyalakan |
| Check the manifests | minSdk bukan 29, paket salah, atau ABI selain arm64-v8a; minSdk yang tidak terbaca hanya peringatan. APK sudah terunggah sebelum langkah ini |
| Java API levels (lint NewApi) | tidak menggagalkan run; lihat artefak `build-reports` |

## 10. SIGSEGV tepat setelah driver Turnip dimuat (log perangkat, Black Shark 2, Android 10)

Gejala (log pengguna, dua percobaan identik): `[vk] driver .../libvulkan_freedreno.so: loaded through adrenotools`, lalu pada
milidetik yang sama `SIGSEGV code 2 (no access)` dengan `host pc == alamat yang diakses`, dinamai `android_get_exported_namespace+0`.

**Terbukti (log + source + ELF dari APK dan zip driver):**
- `adrenotools_open_libvulkan()` berhasil kembali (`android_driver.c:59-61`). Sesudahnya kode hanya menjalankan `dlsym` dan
  `driver_has_gpu()` (`vkCreateInstance`, `vkEnumeratePhysicalDevices`) di thread yang sama (`android_driver.c:62-63`).
- `pc == si_addr` dengan `SEGV_ACCERR` berarti CPU menjalankan instruksi di halaman yang tidak executable
  (`crash_handler`: `fa = si_addr`, `pc = uc_mcontext.pc`).
- `libhook_impl.so` mengekspor `android_get_exported_namespace` sebagai **`OBJECT` 8 byte di `.bss`** (offset `0x21320`, tidak
  executable). Alamat crash selalu berakhir `…320`, tetapi log tidak menyebut nama library, jadi kecocokan ini kuat namun **belum**
  konklusif. Nama yang sama juga diekspor `libmain.so` (objek `.bss`, offset `0x1f77190`) dan sebagai fungsi oleh libdl.
- `libhook_impl.so` bertanda `GLOBAL` karena `-z global` di `CMakeLists.txt:24` (milik proyek, untuk shim Binder Qualcomm 891.x);
  ia mengekspor 389 simbol, 369 di antaranya runtime libc++.
- Pemakaian variabel itu di dalam `libhook_impl.so` benar (memuat penunjuk dari variabel, lalu `blr`), dan diisi dari
  `dlsym(handle "libdl_android.so", "__loader_android_get_exported_namespace")`. Nama dan handle berbeda, jadi variabel itu tidak
  bisa menunjuk ke dirinya sendiri. `crash_handler` juga sudah menangani lompatan ke penunjuk null.
- `libvulkan_freedreno.so` (Turnip v27.0.0-20261213-r3, `minApi 28`): **tidak** mengimpor dan **tidak** memiliki string
  `android_get_exported_namespace`; `GNU_STACK` RW (tanpa exec-stack); `NEEDED` libhardware, libnativewindow, libsync, liblog,
  libm, libz, libdl, libc; memuat string jalur gralloc QCOM.
- Semua library hasil NDK (dan driver) memakai `DT_ANDROID_RELR`; `libmain.so` termuat normal di perangkat itu, jadi format
  relokasi bukan penyebab.
- Di log ada tepat satu penolakan SELinux untuk aplikasi, `{ execstack }`, 4 ms dan 11 ms sebelum baris "loaded". Tidak ada library
  APK atau driver yang meminta exec-stack, jadi asalnya belum diketahui.

**Hasil diagnostik dari perangkat (log-6, empat crash, semuanya identik sampai ke offset):**
- `pc` = `libhook_impl.so` `+0x21320`, simbol `android_get_exported_namespace+0`, di halaman **`rw-p`** (data, tidak executable).
- `lr` = **`/memfd:/system/lib64/libvulkan.so (deleted)` `+0x18804`**, di halaman `--xp`. Pemanggilnya adalah **loader Vulkan milik sistem
  Android**: adrenotools memuat salinannya (lewat `memfd`) ke namespace khusus.
- Mekanisme: loader Vulkan Android 10 memanggil **fungsi** `android_get_exported_namespace`; di namespace itu nama tersebut terikat ke
  **variabel** `libhook_impl.so` (global karena `-z global`), sehingga lompatan mendarat di `.bss`: `SEGV_ACCERR`, `pc == si_addr`.
  Model host mereproduksi sidik jari yang sama persis (bagian ini, uji di host, glibc). Bahwa loader itu mengimpor nama tersebut
  (bukan memperolehnya dengan cara lain) disimpulkan dari `lr` dan `pc`, belum dari membaca `libvulkan.so` perangkat.
- Mengapa tampak khusus Android 10: hook adrenotools mencegat `android_dlopen_ext` dan `android_load_sphal_library` (`libmain_hook.so`),
  yang dipakai loader versi baru; loader Android 10 memakai fungsi privat lain yang kebetulan bertabrakan dengan variabel itu.
  Itu penjelasan yang konsisten dengan bukti, bukan sesuatu yang saya verifikasi di Android lain.

**Dugaan yang gugur (dicatat agar tidak diulang):**
1. Driver Turnip memanggil `android_get_exported_namespace`: salah; driver tidak mengimpor maupun menyimpan string itu. Pemanggilnya
   loader Vulkan sistem.
2. Variabel itu berisi alamatnya sendiri: salah; ia diisi dari `dlsym` pada `libdl_android.so` dengan nama `__loader_...`.
3. Penolakan SELinux `execstack` di log-5 terkait crash: **tidak**; log-6 tidak memuatnya sama sekali (0 kali), crash tetap identik.
4. Format relokasi (`DT_ANDROID_RELR`) atau exec-stack pada library: tidak; semua library memakai RELR dan `libmain.so` termuat normal.

**Perbaikan yang diterapkan** (`android/common/hook_impl.map`, dipasang di `CMakeLists.txt` setelah `-z global`): version script yang
menyembunyikan hanya `android_get_exported_namespace`, `android_link_namespaces`, `android_link_namespaces_all_libs` dari tabel simbol
dinamis `libhook_impl.so`. Selebihnya tetap diekspor (`global: *`): shim Binder (`AIBinder_Class_setTransactionCodeToFunctionNameMap`),
fungsi `hook_*`, `init_hook_param`. Pemakaian internal ketiga variabel itu terselesaikan di dalam library; tidak ada library lain di
APK yang mengimpornya (diperiksa). Tidak mengubah apa pun untuk library yang tidak memakai nama-nama itu, jadi tidak memengaruhi
Android yang lebih baru kecuali bila di sana pun ada panggilan yang jatuh ke variabel itu.
Diuji di host: script ter-link dan menyembunyikan tepat tiga simbol, fungsi tetap diekspor. **Belum diuji dengan lld NDK dan belum
dijalankan di perangkat.** Cara memeriksa APK baru: `readelf --dyn-syms lib/arm64-v8a/libhook_impl.so | grep android_get_exported_namespace`
harus kosong.

**Yang bisa muncul sesudahnya (tidak diketahui):** setelah panggilan itu berhasil, loader Vulkan berlanjut ke langkah berikutnya (memuat
driver lewat hook, `vkCreateInstance`, dll.), dan di sana bisa ada hambatan lain di Android 10. Bila `dlopen` salinan loader gagal,
aplikasi sudah punya jalur mundur ke driver sistem (`FAILED, using the system driver`).

**Diagnostik tetap dipertahankan:** `runtime/platform/android.c` (`describe_addr`, `describe_maps`, dipanggil dari `crash_handler`)
mencetak `*** where:` untuk `pc`, `lr`, dan alamat akses pada SIGSEGV/SIGBUS. Murni diagnostik; tidak mengubah perilaku handler.

## 11. Driver tidak termuat: `cannot locate symbol "call_once"` (log-7, Black Shark 2, Android 10)

**Hasil log-7 (tiga percobaan):**
- Driver sistem (dua percobaan): `Adreno (TM) 640 (api 1.1.87)`, lalu `FATAL ... missing: VK_KHR_timeline_semaphore,
  VK_KHR_shader_float16_int8, VK_KHR_8bit_storage`. Ini batas driver stok GPU itu, bukan bug aplikasi; tidak ada perubahan kode
  yang bisa menambahkan ekstensi yang tidak dimiliki driver.
- Turnip (percobaan ketiga): **tidak ada lagi SIGSEGV** (perbaikan `hook_impl.map` bagian 10 melewati crash itu), dan hook adrenotools
  berjalan, tetapi: `hook_android_dlopen_ext: hook failed: failed to load custom driver: dlopen failed: cannot locate symbol
  "call_once" referenced by .../libvulkan_freedreno.so`. Loader lalu mundur ke driver sistem, sehingga berakhir di FATAL yang sama.

**Analisis `libvulkan_freedreno.so` (Turnip v27.0.0-20261213-r3), dari ELF dan instruksinya:**
- 15 impor yang tidak ada di libc Android 10: `call_once`, `mtx_init/lock/unlock/destroy`, `cnd_init/signal/broadcast/wait/destroy`,
  `thrd_create/join/current/yield` (C11 `<threads.h>`) dan `getpwuid_r`. Jumlah titik panggil: `mtx_lock` 108, `mtx_unlock` 114,
  `mtx_init` 62, `mtx_destroy` 71, `call_once` 15, `thrd_join` 6, `cnd_signal` 6, `cnd_broadcast` 5, `cnd_init` 4, `cnd_wait` 4,
  `thrd_create` 4, `getpwuid_r` 2. `dlopen` hanya melaporkan simbol pertama yang hilang, jadi galat itu menyembunyikan yang lain.
- `mtx_init` dipanggil dengan argumen tipe `1` di 60 dari 62 titik: header tempat driver dibangun memakai `mtx_plain = 1`.
- `minApi: 28` di `meta.json` paket itu tidak benar untuk binarinya. Impor lain yang saya telaah (libc, libm, libandroid, libsync,
  libhardware, `__cxa_*`) tampak aman di Android 10, tetapi itu penilaian dari pengetahuan saya tentang NDK, bukan pengecekan terhadap
  libc perangkat.
- **Koreksi:** saya sempat menulis bahwa fungsi C11 threads baru ada di Android 15 (API 35). Itu keliru. Catatan rilis proyek saudara
  `vaduur/LibertyRecompAndroid` v0.5.9.3 menyebut fungsi itu baru ada sejak Android 11 (API 30). `getpwuid_r` kemungkinan lebih baru
  (dari ingatan saya tentang header bionic, belum diverifikasi).

**Bukti dari proyek saudara, sebagai peringatan:** v0.5.9.3 memuat perbaikan "aplikasi menyediakan fungsi itu di versi lama", tetapi issue
#74 di repo itu (LG V40, Android 10) melaporkan galat `call_once` yang sama, padahal lognya mencatat "preloaded C11 threads for API 29".
Artinya menyediakan fungsi lewat preload di aplikasi tidak cukup di perangkat Android 10 sungguhan. Penyebabnya tidak dijelaskan di sana.

**Yang diterapkan** (`android/common/c11_threads_compat.c`, dikompilasi ke `libhook_impl.so` di `CMakeLists.txt`): definisi untuk 25 fungsi
C11 threads dan `getpwuid_r`. Berbeda dari preload di aplikasi, `libhook_impl.so` sudah terbukti terlihat oleh pustaka di namespace driver
(itulah penyebab crash bagian 10), jadi fungsi yang diekspornya terlihat oleh `dlopen` driver. Asumsi ini **belum** terbukti untuk driver
khususnya: bila hook memuat driver ke namespace lain daripada tempat `libhook_impl.so`, galat yang sama akan muncul lagi.
Desain defensif: bila libc perangkat punya fungsi aslinya (Android 11+), shim memanggilnya (dicari sekali di `libc.so` sendiri, bukan lewat
lingkup global yang akan menemukan shim lagi), sehingga perilaku di sana tidak berubah selain satu panggilan tidak langsung. Versi pthread
hanya berjalan bila libc tidak punya fungsinya. `<threads.h>` tidak di-include (di API 29 ia menandainya tidak tersedia); tipenya tipe pthread
dan `mtx_plain/recursive/timed = 1/2/4` seperti header bionic. `getpwuid_r` tanpa libc melapor "pengguna tidak ditemukan" (hasil NULL), yang
ditangani Mesa dengan mencari tempat lain untuk cache shader.

**Diuji di host (glibc, bukan bionic; tidak dikompilasi dengan NDK dan tidak dijalankan di perangkat):**
- Kompilasi `gcc -Wall -Wextra -Werror` bersih untuk kedua varian.
- Mode fallback (libc dipaksa tanpa fungsinya), 8 thread: `call_once` tepat sekali; hitungan mutex persis (160.000); nilai kembali thread
  termasuk negatif; `mtx_trylock` sibuk; `mtx_timedlock` dan `cnd_timedwait` melapor timeout; mutex rekursif tidak deadlock; `cnd_wait` bangun
  oleh `cnd_signal`; destruktor `tss` jalan. Semua lulus; ThreadSanitizer bersih.
- Mode forwarding (libc punya fungsinya): 480.067 panggilan benar-benar diteruskan ke fungsi asli; semua pemeriksaan lulus.
- Dengan `hook_impl.map`, ke-26 nama tetap terekspor dan helper internal tidak bocor.

**Cara membaca log berikutnya:** (1) driver termuat dan `[vk] gpu 0:` menyebut Turnip/`Adreno (TM) 640` dengan api 1.3 atau lebih: lanjut ke
masalah berikutnya; (2) masih `cannot locate symbol "call_once"`: shim tidak terlihat oleh driver (masalah namespace); (3) simbol lain
yang hilang: laporkan namanya, daftar 15 impor di atas sudah tercakup; (4) crash baru: baris `*** where:` bagian 10 menunjukkan siapa dan di mana.

**Jalur tanpa kode:** paket Turnip yang dibangun untuk API 29 atau lebih rendah tidak butuh shim ini. Tandanya galat `cannot locate symbol` tidak
muncul. Paket yang tidak memuat impor C11 threads/`getpwuid_r` bisa dicek dari ELF-nya; saya bisa memeriksa paket yang Anda unggah.

## 9. Daftar berkas yang berubah

Diubah: `android/botwrecompandroid/app/build.gradle.kts`, `.../src/main/AndroidManifest.xml`,
`.../java/com/botwrecompandroid/BOTWRecompAndroidActivity.java`, `android/deps/build_deps.sh`, `build_ffmpeg.sh`,
`build_gen_deps.sh`, `build_unicorn.sh`, `android/build_gamelib.sh`, `runtime/ui/launcher.mm` (komentar),
`runtime/platform/android.c` (komentar; diagnostik crash, bagian 10), `android/botwrecompandroid/app/src/main/cpp/CMakeLists.txt` (bagian 10 dan 11), `README.md`, `README.pt-BR.md`, `docs/las/README.md`, `docs/las/README.pt-BR.md`,
`docs/las/ANDROID-PORT.md`.

Ditambah: `.github/workflows/android-build.yml`, `android/tools/check_api_compat.sh`,
`android/tools/api_compat_allow.txt`, `android/common/hook_impl.map` (bagian 10), `android/common/c11_threads_compat.c` (bagian 11), `docs/ANDROID10-COMPAT.md` (berkas ini).

Tidak diubah (disengaja): grafis, audio, input, save, native rendering/recompilation, pengaturan performa, `productFlavors`,
`android/probe`, tabel terjemahan.

