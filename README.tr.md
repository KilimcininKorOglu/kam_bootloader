# KAM Bootloader

C ile yazılmış x86 + ARM64 önyükleyici. Bağımsız (freestanding)
çalışır, libc gerektirmez: tek bir UEFI C kaynağı hem x86_64 hem de
AArch64 için derlenir; x86 için ek olarak bir BIOS yolu vardır
(512 baytlık MBR + stage2 sıçrama kodu + C yükü).

- UEFI: tek kaynaktan x86_64 + AArch64.
- BIOS: x86 MBR + stage2 (16 bit gerçek kipinden 64 bit uzun kipe geçiş).
- ARM64 yalnızca UEFI ile açılır; x86 dışında MBR/BIOS yoktur.

## Neleri başlatır

- BIOS ve UEFI'nin ortak kullandığı prepare/commit yükleyici ile ELF64
  çekirdekler; yükleme, parametre ve atlamayı kanıtlayan sabit bir test
  çekirdeğiyle birlikte.
- `LoadImage`/`StartImage` ile üçüncü parti `.EFI` dosyaları (chainload).
- EFI stub içeren Linux çekirdekleri (x86_64 ve AArch64): komut satırı
  `LoadOptions` ile, initrd `LoadFile2` ile verilir (Linux 5.7 veya
  üstü).
- BIOS'ta 64 bit Linux çekirdekleri, initrd ve komut satırıyla birlikte
  Linux'un 64 bit açılış protokolüyle başlar.
- ISO dosyasındaki canlı Linux sistemleri UEFI'de ve BIOS'ta, ISO RAM'e
  kopyalanmadan başlar. ISO'nun açılış seçenekleri ayrı bir menüde görünür.
- Windows 11 kurulum ISO'su da dosyasından başlar (yalnızca UEFI) ve RAM'e
  kopyalanmaz.
- Diğer ISO dosyaları (yalnızca UEFI): KAM imajı RAM'e kopyalar, firmware'e
  CD sürücüsü olarak tanıtır ve içindeki varsayılan yükleyiciyi başlatır.
  Bunun için ISO boyutu kadar boş RAM ve RAM disk destekleyen bir firmware
  (UEFI 2.6) gerekir. Bazı kurulum programları dosyalarını böyle bir sürücüde
  bulamaz.
- Windows yerleşim tespiti, GOP başlık resmi.
- Statik `KAM/KAM.INI` yapılandırması (etiketler, zaman aşımı, varsayılan
  girdi, tuzlanmış SHA-256 açılış parolası, girdi başına initrd/komut
  satırı) ile dinamik çok birimli taramanın birleşimi (kendi ESP'si,
  diğer diskler, veri bölümleri; birime ve yola göre tekilleştirme).
- FAT'ın yanında ext2, ext3, ext4, XFS ve btrfs bölümlerindeki ve düz
  (linear) veya şeritli (striped) LVM mantıksal bölümlerindeki dosyalar,
  sembolik bağlantılar dahil, UEFI ve BIOS'ta okunur.
- btrfs'te alt birimler (subvolume), zlib, lzo veya zstd ile sıkıştırılmış
  dosyalar ve birden çok diske yayılan birimler (single, DUP, RAID 0, 1, 1C3,
  1C4 ve 10) desteklenir.
- Windows bölümlerindeki (NTFS, exFAT) dosyalar UEFI ve BIOS'ta okunur.
- LUKS1 veya LUKS2 ile şifrelenmiş diskler UEFI ve BIOS'ta açılır. KAM
  parolayı menüden önce veya diski menüde seçtiğinizde sorar.
- Yeni çekirdekler `KAM.INI` değişmeden menüye gelir: Linux sistemlerinin
  yazdığı açılış girdileri (Boot Loader Specification) ve UEFI'de tek
  dosyalık çekirdekler (UKI) kendiliğinden listelenir, en yeni sürüm
  önce gelir.
- UEFI ve BIOS'ta aynı menü: ok tuşları, kaydırma, alt menüler, en fazla
  128 girdi ve 4095 karaktere kadar komut satırı.
- Menü, son başlatılan girdiyi ve ondan öncekini işaretler. Bir alt menü,
  her Linux çekirdeğini kurtarma modunda başlatır.
- Menünün renkleri ve logosu `KAM.INI` dosyasından ayarlanır. Menünün ilk
  satırında KAM'ın sürümü yazar.
- Bellek içi açılış günlüğü ConOut'a yansıtılır ve UEFI'de `KAM/BOOT.LOG`
  dosyasına yazılır. Parola denetimi yalnızca sonucu günlüğe yazar,
  parolanın kendisini asla yazmaz. Dosya her zaman 8 KB'tır. KAM onu bir kez
  oluşturur, sonra yalnızca içini değiştirir. Bu yüzden açılış, EFI
  bölümünde yeni yer ayırmaz.

## Dizin yapısı

```
include/kam/   -> başlıklar (UEFI, BIOS, ELF, ISO, yapılandırma, kripto)
src/core/      -> UEFI ve BIOS'un ortak kodu (KAM.INI, menü, bölümler,
                  dosya sistemleri)
src/uefi/      -> UEFI uygulaması, iki mimari tek C kaynak
src/bios/      -> MBR (512B) + 16'dan 64 bite stage2 sıçrama kodu +
                  yükleyici + ana program
src/kernel/    -> test çekirdeği (iki mimari)
src/linux/     -> Linux EFI stub test düzeneği (iki mimari)
linker/        -> mimari başına bağlayıcı betikleri
tools/         -> imaj üreticiler (mkesp/mkiso/mkusb/mkpasswd),
                  inceleyiciler (isoinfo/imgcheck/fatread),
                  QEMU sürücüleri (drive_boot, shot_boot)
install/       -> kam-install ve çekirdek paketlerinin hook'u (POSIX sh)
tests/         -> host birim testleri (firmware gerekmez), kurulum testi
.github/       -> CI iş akışı (ubuntu-latest üzerinde tam matris)
```

## Gereksinimler

macOS:

```sh
brew install nasm lld llvm qemu lizard-analyzer osslsigncode e2fsprogs \
  shellcheck wimlib
```

Linux (CI ile aynı):

```sh
sudo apt-get install -y nasm llvm clang lld \
  qemu-system-x86 qemu-system-arm ovmf qemu-efi-aarch64 pipx \
  osslsigncode xz-utils zstd e2fsprogs shellcheck wimtools
pipx install lizard
```

Secure Boot hedefleri, sürümü sabitlenmiş yaklaşık 11 MB Debian ve
Ubuntu paketi indirir.

Linux'ta Makefile varsayılanları (Homebrew yolları) şöyle geçersiz
kılınır:

```sh
make test-all LLVM=/usr/bin \
  QEMU_X64_FW=/usr/share/OVMF/OVMF_CODE_4M.fd \
  QEMU_AA64_FW=/usr/share/AAVMF/AAVMF_CODE.fd
```

## Hızlı başlangıç

```sh
make test-all   # tam matris: BIOS + UEFI x64/aa64 + ortam + host denetimleri
```

Etkileşimli çalıştırma (doğrulama yapmaz, konsolu kendiniz izlersiniz):

```sh
make run-bios
make run-x64
make run-aa64
```

## Test matrisi

`make test-all` aşağıdakilerin tamamını çalıştırır. QEMU testleri
gerçek firmware'i başlatır (x64'te SeaBIOS/OVMF, aa64'te EDK2 virt) ve
seri çıktıyı doğrular; `shot_boot` ayrıca ekran görüntüsü alıp GOP
piksellerini doğrular.

| Hedef(ler)                                                                                   | Kapsam                                                                                                                                                                                                              |
|----------------------------------------------------------------------------------------------|---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `test-bios`                                                                                  | MBR, stage2 uzun kip girişi, E820 haritası, ELF çekirdek                                                                                                                                                            |
| `unittest`                                                                                   | Host testleri: SHA-256 vektörleri, ELF prepare/commit, yapılandırma ayrıştırma, ISO denetimi; ayrıca `mkesp`/`imgcheck`/`isoinfo` imaj denetimleri                                                                  |
| `check-msvc`                                                                                 | x64 + aa64 kaynakları için clang-cl derleme denetimi                                                                                                                                                                |
| `test-x64`, `test-aa64`                                                                      | Varsayılan açılış test çekirdeğine ulaşır                                                                                                                                                                           |
| `test-chain-x64`, `test-chain-aa64`                                                          | LoadImage/StartImage ile `.EFI` chainload                                                                                                                                                                           |
| `test-iso-x64`, `test-iso-aa64`                                                              | ISO9660 + El Torito denetimi                                                                                                                                                                                        |
| `test-isoboot-x64`                                                                           | ISO içindeki yükleyici RAM diskten başlar                                                                                                                                                                           |
| `test-isobig-x64`                                                                            | Boş RAM'den büyük ISO için mesaj gösterilir                                                                                                                                                                         |
| `test-live-x64`, `test-live-aa64`, `test-livefat-x64`, `test-livefat-aa64`, `test-bios-live` | ISO dosyasındaki canlı Linux sistemi: menüsü, varsayılan girdisi, satır düzenleme ve parola; ISO ext4'te ve FAT'te                                                                                                  |
| `test-winiso`, `test-winiso-x64`, `test-winiso-aa64`, `test-bios-winiso`                     | ISO dosyasındaki Windows kurulumu: değişen `boot.wim` wimlib ile denetlenir, NTFS'ten açılış, ext4'te, FAT'te ve BIOS'ta ret                                                                                        |
| `test-config-x64`, `test-config-aa64`                                                        | `KAM.INI` etiketleri, zaman aşımı, varsayılan girdi                                                                                                                                                                 |
| `test-win-x64`                                                                               | Windows yerleşim tespiti                                                                                                                                                                                            |
| `test-linux-x64`, `test-linux-aa64`                                                          | Linux girişi: komut satırı ve initrd çekirdeğe ulaşır                                                                                                                                                               |
| `test-gop-x64`, `test-gop-aa64`                                                              | GOP başlık resmi, çözünürlük satırı, piksel doğrulama                                                                                                                                                               |
| `test-cd-bios`, `test-cd-efi`                                                                | El Torito CD açılışı, BIOS ve UEFI                                                                                                                                                                                  |
| `test-usb-bios`, `test-usb-efi`                                                              | USB bellek imajı açılışı, BIOS ve UEFI                                                                                                                                                                              |
| `test-multivol-x64`                                                                          | İkinci diskten açılış girdileri                                                                                                                                                                                     |
| `test-parts-x64`                                                                             | Veri bölümünden açılış girdileri                                                                                                                                                                                    |
| `test-pwd-x64`, `test-pwd-aa64`                                                              | Doğru parola açılır                                                                                                                                                                                                 |
| `test-pwddeny-x64`, `test-pwddeny-aa64`                                                      | Yanlış parola reddedilir                                                                                                                                                                                            |
| `test-pwdbad-x64`                                                                            | Bozuk parola özeti açılışı durdurur                                                                                                                                                                                 |
| `test-bigfile-x64`                                                                           | Uzun adlı ve 128KB'den büyük çekirdek dosyası                                                                                                                                                                       |
| `test-fullmenu-x64`                                                                          | Ekrana sığmayan menü, taramada çok uzun dosya adları                                                                                                                                                                |
| `test-menu-x64`, `test-menu-aa64`, `test-bios-menu`                                          | Ok tuşları, Enter ve alt menü                                                                                                                                                                                       |
| `test-longcmd-x64`                                                                           | Uzun komut satırı eksiksiz ulaşır, çekirdeğin keseceği satır reddedilir                                                                                                                                             |
| `test-otherloader-x64`                                                                       | Başka bir diskin varsayılan yükleyicisi (`BOOTX64.EFI`)                                                                                                                                                             |
| `test-nogop-x64`                                                                             | Ekran kartı olmadan açılış                                                                                                                                                                                          |
| `test-bios-32bit`                                                                            | 64 bit desteklemeyen işlemcide mesaj gösterilir                                                                                                                                                                     |
| `test-bios-badaddr`                                                                          | BIOS; 1MB altına veya RAM dışına yerleşen çekirdeği reddeder                                                                                                                                                        |
| `test-bios-highram`                                                                          | BIOS, 1GB'ın ve 4GB'ın üstüne yerleşen çekirdekleri başlatır                                                                                                                                                        |
| `test-bios-bigmap`                                                                           | Çok fazla girdisi olan bellek haritası BIOS açılışını durdurur                                                                                                                                                      |
| `test-bios-config`, `test-bios-bigfile`                                                      | `KAM.INI` dosyasından BIOS menüsü, uzun adlı ve 128KB'tan büyük çekirdek                                                                                                                                            |
| `test-bios-pwd`, `test-bios-pwdbad`                                                          | BIOS parolası: doğru, yanlış ve bozuk                                                                                                                                                                               |
| `test-bios-gpt`                                                                              | GUID bölüm tablolu diskten BIOS açılışı                                                                                                                                                                             |
| `test-bios-linux`                                                                            | BIOS'ta Linux: segmentler, açılış parametreleri, komut satırı ve initrd, 4GB'ın altında ve üstünde                                                                                                                  |
| `test-bios-badlinux`                                                                         | BIOS, bir Linux girdisinin neden başlayamadığını bildirir                                                                                                                                                           |
| `test-bios-core`                                                                             | 64KB'tan çok daha büyük BIOS ana programı; bozuk program açılışı durdurur                                                                                                                                           |
| `test-bios-cfgvol`                                                                           | BIOS, `KAM.INI` dosyasını yalnızca adı verilen birimden alır                                                                                                                                                        |
| `test-noacpi-aa64`                                                                           | ACPI tabloları olmadan açılış: yükleyici tahmini bir seri porta yazmaz                                                                                                                                              |
| `test-secboot-x64`, `test-secboot-aa64`                                                      | Secure Boot: shim, anahtar tanıtma, imzalı dosyalar başlar, imzasız ve ELF dosyaları başlamaz                                                                                                                       |
| `test-fs`                                                                                    | Host testi: `mke2fs` ile üretilen ext2/3/4 imajları ve Linux'un yazdığı XFS, btrfs, NTFS, exFAT, LVM ve LUKS imajları dosya dosya karşılaştırılır, bozuk imajlar AddressSanitizer altında denenir                   |
| `test-ext-x64`, `test-ext-aa64`                                                              | UUID ve etiketle seçilen ext4 bölümünden, sembolik bağlantılar üzerinden Linux açılışı                                                                                                                              |
| `test-fsboot-x64`, `test-fsboot-aa64`, `test-bios-fsboot`                                    | XFS bölümünden, btrfs alt biriminden ve LVM mantıksal bölümünden Linux açılışı; BIOS'ta parolalı `KAM.INI` de oradan okunur                                                                                         |
| `test-subvol-x64`, `test-subvol-aa64`, `test-bios-subvol`                                    | Btrfs alt birimindeki açılış girdisi `KAM.INI` olmadan bulunur                                                                                                                                                      |
| `test-twodisks-x64`, `test-twodisks-aa64`, `test-bios-twodisks`                              | İki diske şeritlenmiş btrfs biriminden Linux açılışı (BIOS'ta iki bölüm)                                                                                                                                            |
| `test-luks-x64`, `test-luks-aa64`, `test-bios-luks`                                          | Şifreli diskten çekirdek açılışı: doğru ve yanlış parola, menüden açılan disk; çekirdek devraldıktan sonra bellekte anahtar kalmaz                                                                                  |
| `test-keys-x64`, `test-keys-aa64`, `test-bios-keys`                                          | Türkçe klavyede disk ve menü parolası, tuşlara yerlerine göre basılır: `KAM.INI` satırı, Tab, AltGr, Caps Lock                                                                                                      |
| `test-bios-ext`, `test-bios-extpwd`                                                          | BIOS: çekirdek, `KAM.INI` ve parola ext bölümünden okunur                                                                                                                                                           |
| `test-bls-x64`, `test-bls-aa64`, `test-bios-bls`                                             | Yeni çekirdek KAM ayarı değişmeden varsayılan olur, birden çok initrd dosyası, tek dosyalık çekirdek, USB bellekteki girdi                                                                                          |
| `test-edit-x64`, `test-edit-aa64`, `test-bios-edit`                                          | Menüde komut satırını tek açılış için değiştirme, tek dosyalık çekirdeğinki dahil                                                                                                                                   |
| `test-state-x64`, `test-state-aa64`, `test-bios-state`                                       | Son ve önceki girdi işaretlenir, `default saved`, kurtarma girdileri; BIOS'ta yalnızca `STATE` dosyasının sektörü değişir                                                                                           |
| `test-bios-stateext`, `test-bios-statedeny`, `test-statedeny-x64`, `test-statedeny-aa64`     | Aynısı, `STATE` ext4 üzerindeyken; `e2fsck` ile denetlenir. Parola girilmeden ve başka bir dosyaya yazılmaz                                                                                                         |
| `test-theme-x64`, `test-theme-aa64`, `test-bios-theme`                                       | Menü, `KAM.INI` içindeki renkleri ve logoyu gösterir, ekran görüntüsüyle denetlenir; bozuk logo gösterilmez                                                                                                         |
| `test-bootlog-x64`, `test-bootlog-aa64`                                                      | `BOOT.LOG` dosyasının boyutu ve yeri değişmez, kısa günlükte eski uzun günlükten yazı kalmaz, eski sürümün kısa dosyası bir kez büyür                                                                               |
| `test-editpwd-x64`, `test-editpwd-aa64`                                                      | Parola düzenleyiciden önce sorulur ve tek açılış için geçerlidir                                                                                                                                                    |
| `test-bios-home`                                                                             | BIOS, `/boot` bölümü olmayan sistemde `KAM.INI` dosyasını `boot/KAM` içinde bulur                                                                                                                                   |
| `test-installed-x64`                                                                         | KAM, Linux kurulu bir diskin ESP'sinde kendi shim'inin yanında: menüde yalnızca başka sistem başlatan programlar görünür                                                                                            |
| `check-install`                                                                              | `shellcheck` kurulum aracında sorun bulmaz                                                                                                                                                                          |
| `test-install`                                                                               | `test-all` dışında: gerçek Debian 13 veya Ubuntu 26.04'e BIOS, UEFI ve Secure Boot'ta kurulum, KAM ile açılış, kaldırma, GRUB ile açılış. `IMAGE=` (ham bulut imajı) ve `PACKAGES=` ister (`tests/test_install.py`) |
| `complexity`                                                                                 | Döngüsel karmaşıklığı 10'u aşan fonksiyon yoktur                                                                                                                                                                    |

Üç hedef daha, sizin verdiğiniz bir çekirdeği başlatır. Bunlar
`test-all` içinde değildir:

```sh
make test-linux-real-bios KERNEL=vmlinuz-virt INITRD=initramfs-virt
make test-linux-real-x64 KERNEL=vmlinuz-virt INITRD=initramfs-virt
make test-linux-real-aa64 KERNEL=vmlinuz-virt INITRD=initramfs-virt
make test-live-real-x64 ISO=debian-live-13.8.0-amd64-standard.iso
make test-live-real-bios ISO=debian-live-13.8.0-amd64-standard.iso
```

## Linux sistemine kurulum

Sisteminize uygun paketi sürüm sayfasından indirin veya `make packages` ile
derleyin (`rpmbuild` gerekir).

```sh
sudo apt install ./kam-bootloader_*_all.deb      # Debian, Ubuntu
sudo dnf install ./kam-bootloader-*.noarch.rpm   # Fedora
sudo tar -C / --no-same-owner -xzf kam-bootloader-*.tar.gz  # diğerleri
```

Paketi kurmak bilgisayarın açılışını değiştirmez. Açılışı bu komut değiştirir:

```sh
sudo kam-install install
```

- `kam-install status`, bilgisayarı neyin başlattığını gösterir.
  `sudo kam-install uninstall`, açılışı önceki önyükleyiciye geri verir.
  Paketi kaldırmak da aynı işi yapar.
- Yeni çekirdekler menüye kendiliğinden gelir. Debian ve Ubuntu'da bir hook,
  `/boot` içindeki her çekirdek için bir girdi yazar. Seçenekler
  `/etc/kernel/cmdline` dosyasından alınır. `kam-install install` bu dosyayı
  çalışan sistemin seçenekleriyle doldurur. Dosyayı değiştirdikten sonra
  `sudo kam-install entries` çalıştırın.
- `/boot`; ext2, ext3, ext4, XFS, btrfs veya FAT olmalıdır. Bir disk bölümünde
  ya da linear veya striped bir LVM mantıksal bölümünde durabilir. BIOS'ta
  birimin tamamı tek diskte olmalıdır. RAID 5 veya 6 kullanan btrfs ile thin,
  RAID veya cache türündeki LVM bölümleri reddedilir, bu durumda hiçbir şey
  değişmez.
- `/boot`, LUKS ile şifrelenmiş bir bölümde olabilir, bkz.
  [Şifreli diskler](#şifreli-diskler). Bu durumda KAM parolayı her açılışta,
  menüden önce sorar. BIOS'ta ise son girdiyi hatırlamaz.
- btrfs'te `/boot`, varsayılan alt birimde veya birimin en üst düzeyindeki bir
  alt birimde (örneğin `@`) olmalıdır.
- UEFI: KAM kendi `EFI/KAM` dizinine kurulur ve ilk açılış kaydı olur. Diğer
  açılış kayıtları kalır, onları firmware'in açılış menüsünden
  başlatabilirsiniz.
- Secure Boot açık UEFI: `kam-install` bu bilgisayar için bir anahtar üretir
  ve KAM'ı onunla imzalar. Sizden bir parola ister. Bilgisayarı yeniden
  başlatın ve mavi ekran gelince 10 saniye içinde bir tuşa basın. Sırayla
  Enroll MOK, Continue ve Yes seçin, parolayı yazın. Ardından
  `sudo kam-install install` komutunu yeniden çalıştırın. Açılış sırası ancak
  o zaman değişir. Anahtar `/var/lib/kam` içinde kalır ve onu yalnızca root
  okuyabilir. root yetkisi olan herkes bu anahtarla program imzalayabilir.
- KAM, sisteminizin kendi shim'ini kullanır, çünkü sisteminizin
  çekirdeklerine o shim güvenir. Paketlerde, shim'i olmayan sistemler için
  Debian'ın shim'i de bulunur.
- Bir GRUB güncellemesi GRUB'ı yeniden ilk sıraya koyabilir. Bunu
  `kam-install status` gösterir, `sudo kam-install install` KAM'ı geri
  getirir.
- BIOS: KAM, ilk bölümden önceki boş sektörlere veya GPT diskteki BIOS
  önyükleme bölümüne yazılır. Oradaki önyükleyicinin sektörleri değişmez.
  Yeterli yer yoksa hiçbir şey yazılmaz.
- BIOS'lu bilgisayar artık açılmıyorsa: USB bellekten bir Linux başlatın, kök
  bölümü `/mnt` dizinine bağlayın ve eski açılış kodunu geri yazın. Buradaki
  `sda`, sistemin diskidir:

  ```sh
  sudo dd if=/mnt/var/lib/kam/mbr.before of=/dev/sda bs=440 count=1
  ```

## Yapılandırma (`KAM/KAM.INI`)

Satır tabanlıdır, bellek ayırmaz; bilinmeyen bölümler ve anahtarlar
yok sayılır:

```ini
timeout 5
default 1
password_salt COST164
password_hash <SHA-256(salt + parola) değerinin 64 hex hanesi>

[kernel]
label Çekirdeğim
path \KAM\KERNEL.ELF

[chain]
label Merhaba
path \KAM\HELLO.EFI

[iso]
label Test ISO
path \KAM\TEST.ISO

[linux]
label Test Linux
path \KAM\VMLINUZ
initrd \KAM\INITRD.IMG
cmdline kam-test console=ttyS0

[menu]
label Eski çekirdekler

[linux]
label Test Linux, önceki
path \KAM\VMLINUZ.OLD

[main]
```

- `[menu]` bir alt menü açar: altındaki girdiler, sonraki `[menu]` veya
  `[main]` satırına kadar oraya girer. KAM'ın kendi bulduğu girdiler ana
  menüde kalır.
- `default` ana menünün satırlarını sayar. Alt menü yazılırsa onun ilk
  girdisi başlar.
- Menüde ok tuşlarını, Page Up/Down, Home, End ve Enter tuşlarını
  kullanın. Esc alt menüden geri döner. Girdinin önündeki tuş o girdiyi
  hemen başlatır. Seçimi hareket ettirince geri sayım durur.
- `e` tuşu, seçili Linux veya `.efi` girdisinin komut satırını açar.
  Örneğin buraya `nomodeset` ekleyebilirsiniz. Enter girdiyi değişen
  satırla başlatır, Esc geri döner. Değişiklik yalnızca bu açılış için
  geçerlidir. Parola ayarlıysa KAM satırı göstermeden önce parolayı sorar.
- Tek dosyalık çekirdeğin (UKI) içindeki komut satırı da değiştirilebilir.
  Ancak Secure Boot açıkken değiştirilemez, çünkü çekirdek değişikliği yok
  sayar.
- `[last]` son başlatılan girdiyi, `[previous]` ondan önceki girdiyi
  gösterir. Hatalı bir çekirdek güncellemesinden sonra `[previous]`,
  çalışan eski çekirdektir. `default saved` satırı son girdiyi varsayılan
  yapar. Bu durumda, siz başka bir girdi seçene kadar geri sayım eski bir
  çekirdeği de başlatabilir.
- KAM bu iki bilgiyi `KAM.INI` dosyasının yanındaki `STATE` dosyasında
  tutar. Bu dosyayı `kam-install` oluşturur. KAM dosyayı kendisi
  oluşturmaz ve boyutunu değiştirmez. KAM, XFS'e ve btrfs'e
  yazmaz. Bu yüzden `/boot` bunlardan birindeyse BIOS'lu bir bilgisayarda son
  girdi hatırlanmaz.
  UEFI'de dosya EFI bölümündedir. `kam-install` kullanmıyorsanız
  dosyayı Linux'ta, `KAM.INI` dosyasının dizininde oluşturun:

  ```sh
  { printf KAMSTATE; head -c 504 /dev/zero; } > STATE
  ```

- Kurtarma alt menüsü ("Recovery mode") menünün son satırıdır. Bu diskteki
  her Linux girdisi orada bir kez daha bulunur. Bu girdiler `quiet` ve
  `splash` olmadan, `single nomodeset` seçenekleriyle başlar. `KAM.INI`
  içindeki bir `recovery` satırı başka seçenekler belirler. Secure Boot
  açıkken tek dosyalık çekirdekler (UKI) orada yer almaz.
- `single` seçeneği root parolasını sorar. Birçok Debian sisteminde olduğu
  gibi root parolası yoksa kimse giriş yapamaz. İhtiyaç duymadan önce
  `sudo passwd root` ile bir parola belirleyin. Ubuntu'da `kam-install` bunun
  yerine `recovery nomodeset` yazar. Bu seçenek Ubuntu'nun kendi kurtarma
  menüsünü açar.
- `keyboard` satırı, menü parolasında ve şifreli disk parolasında kullanılacak
  klavye düzenini belirler. İlk `[...]` satırının üstüne yazılır:

  ```ini
  keyboard trq
  ```

  | Satır                 | Düzen                  |
  |-----------------------|------------------------|
  | `us`                  | ABD, satır yoksa da bu |
  | `trq`, `trf`          | Türkçe Q, Türkçe F     |
  | `uk`                  | İngiltere              |
  | `de`, `de-nodeadkeys` | Almanca                |
  | `fr`, `fr-nodeadkeys` | Fransızca              |
  | `es`, `es-nodeadkeys` | İspanyolca             |

  `kam-install` düzeni Linux'tan alır ve bu satırı yazar. Satır zaten varsa
  ona dokunmaz. Parola ekranı düzeni gösterir, Tab tuşu düzeni o açılış için
  değiştirir. Komut satırı düzenleyicisi ABD düzenini kullanır.
- UEFI firmware'i her tuşu bildirmez. UEFI'de rakamları sayı tuş takımından
  değil, harflerin üstündeki sıradan yazın. Sol Shift tuşunun yanındaki tuş
  (birçok klavyede `<` ve `>`) çalışmaz. Bu iki karakter için Tab ile ABD
  düzenine geçin.
- BIOS'ta sol Shift tuşunun yanındaki tuş, AltGr ile birlikte karakter
  vermez. Bazı BIOS'lar USB klavyede bu tuşu hiç bildirmez. Bu durumda da Tab
  ile ABD düzenine geçin.
- UEFI, seri hattan gelen karakterleri olduğu gibi alır. BIOS'ta seri hat ABD
  klavyesi sayılır. Bu yüzden Tab ile ABD düzenine geçin.
- Menünün renkleri ve logosu, ilk `[...]` satırının üstüne yazılır:

  ```ini
  background #181c28
  text #d8dce8
  selected_background #f0a840
  selected_text #000000
  logo \KAM\LOGO.BMP
  ```

  Bu satırların hepsi isteğe bağlıdır. `background` arka planın, `text`
  yazının, `selected_background` ve `selected_text` seçili satırın rengidir.
  KAM, yazılmayan renklerin yerine okunabilir renkler seçer. Logo, sıkıştırması
  olmayan 24 veya 32 bit bir BMP resmidir ve `KAM.INI` dosyasının bölümünde
  durur. Ekrana sığmayan logo gösterilmez. BIOS'ta menü, 16 metin renginden en
  yakın olanlarını kullanır ve logo göstermez.
- `volume` satırı olan girdi, dosyalarını o bölümden alır. Bölümü
  `lsblk -f` komutunun gösterdiği UUID ile veya etiketiyle belirtin:

  ```ini
  [linux]
  label Debian
  volume 15c26993-ac30-424a-9c4b-faec4434d234
  path /vmlinuz
  initrd /initrd.img
  cmdline root=UUID=15c26993-ac30-424a-9c4b-faec4434d234 ro
  ```

  Bu satır yoksa dosyalar `KAM.INI` dosyasının bulunduğu birimdedir.
  ext2, ext3, ext4, XFS ve btrfs'te dosya adlarında büyük/küçük harf ayrımı
  vardır.
- KAM, NTFS'te sıkıştırılmış veya şifrelenmiş dosyaları okumaz ve NTFS'e
  hiç yazmaz.
- btrfs'te yol, birimin en üst düzeyinden başlar ve alt birimin adını içerir:
  `path /@/boot/vmlinuz`. KAM açılış girdilerini ve BIOS'ta `KAM.INI`
  dosyasını varsayılan alt birimde, en üst düzeyde ve oradaki alt birimlerde
  arar. Bunların altındaki snapshot'ların içine bakmaz.
- KAM, UEFI'de Linux bölümlerinin kök dizinindeki ve `/boot` dizinindeki
  `KERNEL.ELF`, `.EFI` ve `.ISO` dosyalarını da listeler.

### ISO dosyasındaki canlı Linux sistemleri

ISO'yu KAM'ın okuyabildiği bir bölüme koyun. FAT 4 GB'tan büyük dosya kabul
etmez, ext4 eder. KAM, UEFI'de ISO dosyalarını alışılmış yerlerde kendisi
bulur. BIOS'ta veya başka bir yerdeki dosya için `KAM.INI` dosyasına bir girdi
yazın:

```ini
[iso]
label Ubuntu 26.04
volume 1234-ABCD
path /iso/ubuntu-26.04.1-desktop-amd64.iso
```

- ISO menüde tek satırdır. Seçtiğinizde ikinci bir menü ISO'nun kendi
  girdilerini gösterir, örneğin "Try or Install" ve "Safe graphics". Esc geri
  döner. Ana menünün geri sayımı burada da geçerlidir, süre dolunca ISO'nun
  varsayılan girdisi başlar. `e` tuşu seçenekleri değiştirir.
- KAM bu girdileri ISO'daki `boot/grub/loopback.cfg` dosyasından okur. Ubuntu
  26.04, Debian 13 live, Fedora Workstation 44 ve Arch Linux ile denendi. Bu
  dosyası olmayan ISO, UEFI'de RAM'e kopyalanır, BIOS'ta açılmaz.
- KAM çekirdeği ve initrd dosyasını ISO'dan okur. Ardından canlı sistem ISO
  dosyasını kendisi arar. Bu yüzden ISO'nun yolunda boşluk veya tırnak
  olmamalı, disk şifreli olmamalıdır. LVM mantıksal bölümündeki ISO'yu Ubuntu
  ve Fedora bulur, Debian ve Arch bulamaz. btrfs'te dosya varsayılan alt
  birimde olmalıdır.
- Secure Boot açıkken bilgisayarınızdaki shim, ISO'daki çekirdeğin üreticisini
  tanımayabilir. KAM bu durumda UEFI'de ISO'yu RAM'e kopyalar ve ISO'nun kendi
  yükleyicisini başlatır.
- KAM, seçeneklerinde ISO'nun yeri yazmayan girdileri göstermez, çünkü o
  girdilerin sistemi dosyalarını bulamaz. Debian live ISO'sunun "Start
  installer" girdileri böyledir.

### ISO dosyasından Windows kurulumu

KAM, UEFI'de Windows kurulumunu Microsoft'un sunduğu ISO dosyasından başlatır.
Dosya değişmez ve RAM'e kopyalanmaz.

- ISO'yu NTFS veya exFAT bir bölüme koyun. Bu bölümü Windows'un da okuması
  gerekir. Bu yüzden ISO ext4, XFS, btrfs, LVM mantıksal bölümü veya şifreli
  disk üzerinde olamaz. FAT bölümünde de çalışmaz. Böyle bir durumda KAM
  bunu bir mesajla bildirir.
- KAM, bölümün kök dizinindeki ISO'yu kendisi bulur. Başka bir yerdeki dosya
  için Linux ISO'sunda olduğu gibi `volume` ve `path` satırlı bir `[iso]`
  girdisi yazın.
- Kurulum disk sorduğunda ISO'nun bulunduğu diskteki boş alanı veya başka bir
  diski seçebilirsiniz. Kurulum, dosyalarını ISO'nun bölümünden okur. Bu yüzden
  KAM bölümü korur: Windows bölümün silinmesine ve biçimlendirilmesine izin
  vermez. Bunun için bölümün kök dizininde 2 MB'lık bir `KAM-LOCK.SYS` dosyası
  oluşturulur. Bu dosyayı kurulumdan sonra silebilirsiniz. Bölümde 2 MB boş yer
  yoksa koruma kurulamaz. Bu durumda ekranda bir uyarı görünür ve kurulum
  30 saniye sonra başlar.
- Bu bölümü `diskpart` ile de silmeye çalışmayın. Windows silmeyi reddeder,
  ancak bu deneme ISO'nun bağlantısını keser ve kurulum başarısız olur. Bu
  durumda bilgisayarı yeniden başlatın.
- KAM, kuruluma yalnızca bellekte küçük bir program ekler. Bu program, Windows
  başladıktan sonra ISO'yu yeniden CD sürücüsü olarak bağlar. Ardından kurulum
  devam eder. Secure Boot açıkken de çalışır.
- x64 için Windows 11 26H2 ile QEMU'da denendi. Windows'u kendi yöntemiyle
  başlatan (içinde `winpeshl.ini` bulunan) değiştirilmiş ISO'lar reddedilir.
- BIOS'ta KAM, Windows ISO'sunu başlatmaz.

### Şifreli diskler

KAM, `cryptsetup` ile LUKS1 veya LUKS2 biçiminde şifrelenmiş bölümleri açar.
Şifreleme yöntemi, yaygın olan `aes-xts-plain64` olmalıdır. Parola için
PBKDF2, Argon2i ve Argon2id desteklenir. KAM bu disklerden yalnızca okur,
onlara yazmaz.

- Her şifreli disk menüde bir satırdır: "Open the encrypted disk ...". KAM
  parolayı yalnızca bu satırı seçtiğinizde sorar. Disk açılınca içindeki
  çekirdekler menüye gelir.
- Diskin menüden önce açılması için `KAM.INI` dosyasında ilk `[...]` satırının
  üstüne bir satır yazın. UUID'yi `cryptsetup luksUUID` komutu gösterir:

  ```ini
  unlock 3f0c2a5e-6f0b-4c0e-9d55-0d6c6f1b7a10
  ```

  Üç deneme hakkınız vardır. Esc, diski açmadan menüye geçer. Bu diskin
  Linux girdileri, KAM'ın başladığı diskin girdileri gibi sıralanır.
- BIOS'lu bir bilgisayarda `KAM.INI` yalnızca şifreli bir diskteyse KAM
  parolayı hemen sorar.
- Linux parolayı bir kez daha sorar. KAM parolayı Linux'a aktarmaz.
- Parola ekranı klavye düzenini gösterir, Tab tuşu düzeni değiştirir.
  Ayrıntılar `KAM.INI` bölümündeki `keyboard` maddesindedir. BIOS'lu bir
  bilgisayarda `KAM.INI` şifreli diskteyse `kam-install` düzeni açılış koduna
  yazar. Düzeni değiştirdikten sonra `kam-install install` komutunu yeniden
  çalıştırın.
- LUKS2'nin olağan ayarlarında KAM, parolayı denetlemek için 1 GB'a kadar boş
  RAM ve her anahtar yuvası (key slot) için birkaç saniye ister (Apple M1
  Max'te 3 saniye). `cryptsetup luksConvertKey` komutu bu maliyeti
  düşürebilir.
- KAM, çekirdek devralmadan önce anahtarları bellekten siler. UEFI firmware'i
  son basılan tuşları kendi tamponlarında tutar, KAM bunları silemez.
- Şifreli bölümün içinde LVM mantıksal bölümü olabilir. Bunun tersi, yani
  şifrelenmiş bir mantıksal bölüm açılmaz. Başlığı ayrı duran diskler, TPM gibi
  token'lar ve şifrelemesi o sırada değiştirilen diskler de desteklenmez.

### Linux sistemlerinin girdileri

KAM her açılışta, okuyabildiği bütün bölümlerden şu dosyaları okur:

- `/loader/entries/*.conf`; bu dizin yoksa `/boot/loader/entries/*.conf`.
  Örneğin Fedora her çekirdek için böyle bir dosya yazar.
- `/EFI/Linux/*.efi` (veya `/boot/EFI/Linux/*.efi`): çekirdek, initrd ve
  komut satırı tek dosyadadır. Yalnızca UEFI'de çalışır.

Bu girdiler `KAM.INI` girdilerinden sonra gelir. `KAM.INI` yoksa ilki
varsayılan girdidir. KAM'ın başladığı disk dışındaki disklerin bu tür
girdileri menünün sonunda durur, bu yüzden takılan bir USB bellek
varsayılan girdiyi değiştirmez. BIOS yalnızca açılış diskini okur.

- KAM başlatamayacağı girdiyi listelemez: başka bir mimari, `devicetree`,
  `profile`, ağ adresi veya BIOS'ta bir `.efi` dosyası.
- Dosya adındaki açılış sayacı tükenmiş girdi listenin sonuna gider. KAM
  sayacı değiştirmez.
- Girdide tek başına duran `$kernelopts` gibi bir sözcük değerini
  `grub2/grubenv` dosyasından alır. Sözcük içindeki `$` olduğu gibi kalır.

Parola satırlarını şununla üretin:

```sh
python3 tools/mkpasswd.py --timeout 5
```

Araç parolayı size sorar. 1 ile 63 arasında ASCII karakter kullanın;
açılış ekranı başka karakter (örneğin ş, ğ, ı) almaz. Yalnızca tuzlanmış
özet saklanır; parolanın kendisi hiçbir yere yazılmaz.

- Parola satırları dosyanın her yerinde geçerlidir.
- Çalışamayacak bir parola ayarı (bozuk özet, yanlış yazılmış anahtar)
  açılışı bir mesajla durdurur. Okunamayan veya 32768 bayttan büyük bir
  `KAM.INI` de açılışı durdurur. Dosyayı başka bir sistemden düzeltin.
- Aynı dosya UEFI ve BIOS'ta aynı parolayla çalışır. BIOS yolu
  `[kernel]` ve `[linux]` girdilerini başlatır, diğerleri için mesaj gösterir. Yalnızca
  açılış diskini okur: `KAM.INI`, içinde `KAM` veya `boot/KAM` dizini olan ilk bölümden,
  CD'de ise FAT açılış imajından gelir.
- ESP'ye yazabilen herkes parola satırlarını silebilir.

## Secure Boot

Secure Boot açık bilgisayarlar yalnızca imzalı programları başlatır. KAM
bunun için shim kullanır: Microsoft'un imzaladığı bu küçük yükleyici
KAM'ı başlatır, KAM ise sizin anahtarınızla imzalanır. Anahtarı
bilgisayara bir kez tanıtırsınız.

1. Anahtar üretin. `kam.key` dosyasını gizli ve deponun dışında tutun:

   ```sh
   openssl req -x509 -newkey rsa:2048 -nodes -sha256 -days 3650 \
     -subj "/CN=My KAM key" -keyout kam.key -out kam.crt
   ```

2. USB imajını derleyin. Derleme shim'i Debian'dan indirir ve SHA-256
   değerini denetler:

   ```sh
   make usb-secboot-img SB_KEY=/yol/kam.key SB_CERT=/yol/kam.crt
   ```

3. `build/usb_secboot.img` dosyasını USB belleğe yazın ve bilgisayarı
   oradan başlatın. İlk açılışta `Security Violation` görünür. Enter'a,
   ardından 10 saniye içinde herhangi bir tuşa basın. Sırayla şunları
   seçin: Enroll key from disk, USB birimi, `kam-secure-boot.cer`,
   Continue, Yes, Reboot.

- Çekirdeklerinizi ve `.EFI` programlarınızı aynı anahtarla imzalayın:
  `osslsigncode sign -h sha256 -certs kam.crt -key kam.key -in vmlinuz -out vmlinuz.signed`.
  Microsoft imzalı programlar da başlar.
- ELF dosyası imza taşımadığı için `[kernel]` girdileri Secure Boot
  açıkken başlamaz.
- `KAM.INI` ve initrd imzalı değildir. ESP'ye yazabilen herkes, çekirdek
  komut satırı dahil, bunları değiştirebilir.
- Bazı bilgisayarlarda önce firmware ayarlarından "Microsoft 3rd Party
  UEFI CA" seçeneğine izin vermeniz gerekir.

## İmaj üreticiler

- `tools/mkesp.py`: bölümlü ESP disk imajı (açılabilir FAT16 ESP,
  isteğe bağlı ikinci veri bölümü ya da El Torito EFI açılış imajları
  için bölümsüz superfloppy). Salt Python'dur, mtools gerekmez.
- `tools/mkiso.py`: El Torito kataloğu taşıyan en küçük ISO9660 imajı;
  hem BIOS hem EFI açılış yolunu içerir.
- `tools/mkusb.py`: USB bellek imajı: MBR + ilk bölümden önceki boşlukta
  stage2 + tek bir FAT birimi (`mkesp.py --superfloppy`). BIOS ve UEFI
  aynı `KAM.INI` dosyasını ve çekirdekleri buradan okur. `make usb-img`
  örnek bir imaj üretir: `build/usb.img`. `--gpt` ile diskte GUID bölüm
  tablosu olur ve stage2 bir BIOS boot bölümünde durur.
  `--config-volume` ile BIOS yolu `KAM.INI` dosyasını yalnızca bu UUID'ye
  veya etikete sahip birimden alır.
- `tools/mkstage2.py`: BIOS yükleyicisinin parçalarını birleştirir ve ana
  programın sağlama değerini yazar.
- `tools/mkpkg.py`: `.deb` paketi ve diğer sistemler için arşiv.
- `tools/addpart.py`: bir dosya sistemi imajını MBR disk imajına sonraki
  bölüm olarak ekler.
- `tools/isoinfo.py`, `tools/imgcheck.py`, `tools/fatread.py`:
  testlerin kullandığı host tarafı inceleyiciler (ISO listeleme,
  FAT yapısal denetimi, dosya çıkarma).

## CI

`.github/workflows/ci.yaml`, yukarıdaki Linux bağımlılıklarını kurar ve
her push ve pull request'te `ubuntu-latest` üzerinde `make test-all`
çalıştırır. İkinci bir iş paketleri derler, `.deb` ve `.rpm` paketlerini kurar.

## Lisans

MIT, bkz. `LICENSE`. `third_party` dizininde zstd (BSD-3-Clause), zlib
(zlib lisansı), BearSSL (MIT) ve Monocypher (BSD-2-Clause) kütüphanelerinin
parçaları ile xkeyboard-config'in (MIT) klavye düzenleri bulunur. Her birinin kendi `LICENSE`
dosyası vardır. `make licenses`, bir sürümdeki tüm üçüncü taraf kodların lisans
metinlerini `build/THIRD_PARTY_LICENSES.txt` dosyasına yazar. Paketler bu
dosyayı içerir.