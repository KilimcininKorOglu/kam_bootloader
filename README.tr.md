# KAM Bootloader

[![ci](https://github.com/KilimcininKorOglu/kam_bootloader/actions/workflows/ci.yaml/badge.svg)](https://github.com/KilimcininKorOglu/kam_bootloader/actions/workflows/ci.yaml)

[English](README.md) | Türkçe

KAM, UEFI veya BIOS kullanan PC'ler ve UEFI kullanan ARM64 bilgisayarlar için bir bootloader'dır. Linux'u, diğer EFI programlarını ve ISO dosyalarını tek bir menüden başlatır. Kurulu bir Linux sisteminde GRUB'ın yerini alabilir. C ile yazılmıştır ve C kütüphanesi gerektirmez.

> **Durum:** KAM, QEMU'da gerçek Linux sistemleriyle ve Windows 11 kurulumuyla test edildi. Fiziksel bilgisayarlarda henüz denenmedi. Kurmadan önce, içinde bir Linux sistemi olan bir USB belleği hazır bulundurun.

## İçindekiler

- [Özellikler](#özellikler)
- [Desteklenen platformlar](#desteklenen-platformlar)
- [Kurulum](#kurulum)
- [USB bellekten başlatma](#usb-bellekten-başlatma)
- [Menü](#menü)
- [Ayarlar](#ayarlar)
- [Linux sistemlerinin girdileri](#linux-sistemlerinin-girdileri)
- [Diskler ve dosya sistemleri](#diskler-ve-dosya-sistemleri)
- [Şifreli diskler](#şifreli-diskler)
- [ISO dosyaları](#iso-dosyaları)
- [Secure Boot](#secure-boot)
- [Geliştirme](#geliştirme)
- [Lisans](#lisans)

## Özellikler

- **Linux kernel'ları**, initrd ve komut satırıyla birlikte UEFI'de ve BIOS'ta başlar.
- **Yeni kernel'lar menüye kendiliğinden gelir:** KAM, Linux sistemlerinin yazdığı açılış girdilerini (Boot Loader Specification) ve UEFI'de tek dosyalık kernel'ları (UKI) okur. En yeni sürüm önce gelir, ayarları değiştirmeniz gerekmez.
- **Kurulum aracı:** `kam-install`, KAM'ı çalışan bir Linux sisteminin bootloader'ı yapar. İsterseniz açılışı eski bootloader'a geri verir.
- **Dosya sistemleri:** FAT, ext2, ext3, ext4, XFS, btrfs, NTFS ve exFAT okunur. Bunlar LVM içinde de olabilir.
- **Şifreli diskler:** LUKS1 ve LUKS2 açılır. Parola, kendi klavye düzeninizle yazılır.
- **ISO dosyaları:** Canlı Linux sistemleri ve Windows 11 kurulumu, RAM'e kopyalanmadan ISO dosyasından başlar.
- **Secure Boot**, shim ve kendi anahtarınızla çalışır.
- **Menü:** alt menüler, en fazla 128 girdi, komut satırı düzenleyicisi, kurtarma girdileri, son ve önceki girdinin işaretlenmesi, parola, renkler ve logo.

## Desteklenen platformlar

|                                            | UEFI x86_64 | UEFI AArch64                   | BIOS x86_64            |
|--------------------------------------------|-------------|--------------------------------|------------------------|
| Linux kernel'ları                          | var         | var                            | var, 64 bit kernel'lar |
| Linux sistemlerinin açılış girdileri       | var         | var                            | var                    |
| Tek dosyalık kernel (UKI), `.EFI` programı | var         | var                            | yok                    |
| `loopback.cfg` içeren canlı Linux ISO'su   | var         | var                            | var                    |
| Diğer ISO dosyaları, RAM üzerinden         | var         | var                            | yok                    |
| Windows 11 kurulum ISO'su                  | var         | yalnızca test imajıyla denendi | yok                    |
| KAM protokolünü kullanan ELF64 kernel      | var         | var                            | var                    |
| Secure Boot                                | var         | var                            | yok                    |
| KAM'ın okuduğu diskler                     | hepsi       | hepsi                          | açılış diski           |
| `kam-install`                              | var         | gerçek sistemde denenmedi      | var                    |

- UEFI'de Linux kernel'ı bir EFI stub içermelidir. initrd için Linux 5.7 veya üstü gerekir.
- `kam-install`; Debian 13, Ubuntu 26.04 ve Fedora 44 ile denendi.

## Kurulum

Sisteminize uygun paketi [sürüm sayfasından](https://github.com/KilimcininKorOglu/kam_bootloader/releases) indirin veya [kendiniz derleyin](#derleme).

```sh
sudo apt install ./kam-bootloader_*_all.deb      # Debian, Ubuntu
sudo dnf install ./kam-bootloader-*.noarch.rpm   # Fedora
sudo tar -C / --no-same-owner -xzf kam-bootloader-*.tar.gz  # diğerleri
```

Paketi kurmak bilgisayarın açılışını değiştirmez. Açılışı bu komut değiştirir:

```sh
sudo kam-install install
```

Kurulum aracı bütün denetimleri bitirmeden diske hiçbir şey yazmaz. UEFI'de `efibootmgr`, Secure Boot açıkken ayrıca `mokutil`, `sbsign` ve `openssl` gerekir.

| Komut                        | Ne yapar                                                                          |
|------------------------------|-----------------------------------------------------------------------------------|
| `sudo kam-install install`   | KAM'ı bootloader yapar. Kurulumu onarmak için yeniden çalıştırabilirsiniz.        |
| `sudo kam-install status`    | Bilgisayarı neyin başlattığını gösterir                                           |
| `sudo kam-install update`    | Yeni KAM sürümünün dosyalarını kopyalar. deb ve rpm paketleri bunu kendisi yapar. |
| `sudo kam-install entries`   | Açılış girdilerini yeniden yazar. Kernel seçeneklerini değiştirince çalıştırılır. |
| `sudo kam-install uninstall` | Açılışı önceki bootloader'a geri verir                                            |

Yeni bir deb veya rpm paketi kurduğunuzda KAM güncellenir. tar.gz kullanıyorsanız arşivi açtıktan sonra `sudo kam-install update` çalıştırın.

deb veya rpm paketini kaldırmak da açılışı geri verir. `KAM.INI`, `/etc/kernel/cmdline` ve `/var/lib/kam` diskte kalır.

### `/boot` için gerekenler

- `/boot`; ext2, ext3, ext4, XFS, btrfs veya FAT olmalıdır. Bir disk bölümünde ya da linear veya striped bir logical volume'de (LVM) durabilir. BIOS'ta birimin tamamı tek diskte olmalıdır. RAID 5 veya 6 kullanan btrfs ile thin, RAID veya cache türündeki logical volume'ler reddedilir. Bu durumda hiçbir şey değişmez.
- btrfs'te `/boot`, varsayılan subvolume'de veya birimin en üst düzeyindeki bir subvolume'de (örneğin `@`) olmalıdır.
- `/boot`, LUKS ile şifrelenmiş bir bölümde olabilir, bkz. [Şifreli diskler](#şifreli-diskler). Bu durumda KAM parolayı her açılışta, menüden önce sorar. BIOS'ta ise son girdiyi hatırlamaz.

### Yeni kernel'lar

Yeni kernel'lar menüye kendiliğinden gelir. Debian ve Ubuntu'da bir hook, `/boot` içindeki her kernel için bir girdi yazar. Seçenekler `/etc/kernel/cmdline` dosyasından alınır. `kam-install install` bu dosyayı çalışan sistemin seçenekleriyle doldurur. Dosyayı değiştirdikten sonra `sudo kam-install entries` çalıştırın.

### UEFI

- KAM kendi `EFI/KAM` dizinine kurulur ve ilk açılış kaydı olur. Diğer açılış kayıtları kalır, onları firmware'in açılış menüsünden başlatabilirsiniz.
- Bir GRUB güncellemesi GRUB'ı yeniden ilk sıraya koyabilir. Bunu `kam-install status` gösterir, `sudo kam-install install` KAM'ı geri getirir.

### Secure Boot açık UEFI

`kam-install` bu bilgisayar için bir anahtar üretir ve KAM'ı onunla imzalar. Anahtarı bir kez onaylarsınız:

1. `sudo kam-install install` çalıştırın. Komut sizden yeni bir parola ister.
2. Bilgisayarı yeniden başlatın ve mavi ekran gelince 10 saniye içinde bir tuşa basın.
3. Sırayla Enroll MOK, Continue ve Yes seçin, parolayı yazın.
4. `sudo kam-install install` komutunu yeniden çalıştırın. Açılış sırası ancak o zaman değişir.

Anahtar `/var/lib/kam` içinde kalır ve onu yalnızca root okuyabilir. root yetkisi olan herkes bu anahtarla program imzalayabilir. KAM, sisteminizin kendi shim'ini kullanır, çünkü sisteminizin kernel'larına o shim güvenir. Paketlerde, shim'i olmayan sistemler için Debian'ın shim'i de bulunur.

### BIOS

KAM, ilk bölümden önceki boş sektörlere veya GPT diskteki BIOS boot bölümüne yazılır. Oradaki bootloader'ın sektörleri değişmez. Yeterli yer yoksa hiçbir şey yazılmaz.

Bilgisayar artık açılmıyorsa USB bellekten bir Linux başlatın, kök bölümü `/mnt` dizinine bağlayın ve eski açılış kodunu geri yazın. Buradaki `sda`, sistemin diskidir:

```sh
sudo dd if=/mnt/var/lib/kam/mbr.before of=/dev/sda bs=440 count=1
```

## USB bellekten başlatma

Sürüm sayfasında x86_64 bilgisayarlar için küçük bir imaj bulunur: `kam-*-usb.img.gz`. İmaj, BIOS'ta ve Secure Boot kapalıyken UEFI'de açılır. Secure Boot için [kendi anahtarınızla bir imaj derleyin](#kendi-anahtarınızla-usb-bellek).

İmajı USB belleğe yazın. **Bu işlem bellekteki her şeyi siler.** `sdX` USB bellektir, adını `lsblk` gösterir:

```sh
gunzip -c kam-*-usb.img.gz | sudo dd of=/dev/sdX bs=4M conv=fsync
```

- UEFI'de menü, bilgisayarın disklerindeki sistemleri de listeler. BIOS'ta KAM yalnızca USB belleği okur.
- İmajda `KAM.INI` yoktur. İlk girdi küçük bir test kernel'ıdır. Bu kernel 5 saniye sonra başlar, bir mesaj yazar ve durur. Geri sayımı durdurmak için bir ok tuşuna basın.
- Bellekte 64 MB'lık tek bir FAT birimi olur. Kernel'larınızı ve onları gösteren bir `KAM/KAM.INI` dosyasını buraya koyun.

## Menü

| Tuş                                 | Ne yapar                                       |
|-------------------------------------|------------------------------------------------|
| Ok tuşları, Page Up/Down, Home, End | Seçimi hareket ettirir ve geri sayımı durdurur |
| Enter                               | Seçili girdiyi başlatır veya alt menüyü açar   |
| Girdinin önündeki tuş               | O girdiyi hemen başlatır                       |
| `e`                                 | Girdinin komut satırını açar                   |
| Esc                                 | Alt menüden veya düzenleyiciden geri döner     |

Menünün ilk satırında KAM'ın sürümü yazar.

### Komut satırını değiştirme

`e` tuşu, seçili Linux veya `.efi` girdisinin komut satırını açar. Örneğin buraya `nomodeset` ekleyebilirsiniz. Enter girdiyi değişen satırla başlatır. Değişiklik yalnızca bu açılış için geçerlidir. Parola ayarlıysa KAM satırı göstermeden önce parolayı sorar.

Tek dosyalık kernel'ın (UKI) içindeki komut satırı da değiştirilebilir. Ancak Secure Boot açıkken değiştirilemez, çünkü kernel değişikliği yok sayar.

### Son ve önceki girdi

`[last]` son başlatılan girdiyi, `[previous]` ondan önceki girdiyi gösterir. Hatalı bir kernel güncellemesinden sonra `[previous]`, çalışan eski kernel'dır. `KAM.INI` içindeki `default saved` satırı son girdiyi varsayılan yapar. Bu durumda, siz başka bir girdi seçene kadar geri sayım eski bir kernel'ı da başlatabilir.

KAM bu iki bilgiyi `KAM.INI` dosyasının yanındaki `STATE` dosyasında tutar. Bu dosyayı `kam-install` oluşturur. KAM dosyayı kendisi oluşturmaz ve boyutunu değiştirmez. KAM; XFS'e, btrfs'e ve şifreli diske yazmaz. Bu yüzden `/boot` bunlardan birindeyse BIOS'lu bir bilgisayarda son girdi hatırlanmaz. UEFI'de dosya EFI bölümündedir. `kam-install` kullanmıyorsanız dosyayı Linux'ta, `KAM.INI` dosyasının dizininde oluşturun:

```sh
{ printf KAMSTATE; head -c 504 /dev/zero; } > STATE
```

### Kurtarma modu

Kurtarma alt menüsü ("Recovery mode") menünün son satırıdır. Bu diskteki her Linux girdisi orada bir kez daha bulunur. Bu girdiler `quiet` ve `splash` olmadan, `single nomodeset` seçenekleriyle başlar. `KAM.INI` içindeki bir `recovery` satırı başka seçenekler belirler. Secure Boot açıkken tek dosyalık kernel'lar (UKI) orada yer almaz.

`single` seçeneği root parolasını sorar. Birçok Debian sisteminde olduğu gibi root parolası yoksa kimse giriş yapamaz. İhtiyaç duymadan önce `sudo passwd root` ile bir parola belirleyin. Ubuntu'da `kam-install` bunun yerine `recovery nomodeset` yazar. Bu seçenek Ubuntu'nun kendi kurtarma menüsünü açar.

### Açılış günlüğü

KAM, UEFI'de yaptıklarını kendi birimindeki `KAM/BOOT.LOG` dosyasına yazar. Parola denetiminin yalnızca sonucu yazılır, parolanın kendisi asla yazılmaz. Dosya her zaman 8 KB'tır. KAM onu bir kez oluşturur, sonra yalnızca içini değiştirir. Bu yüzden açılış, EFI bölümünde yeni yer ayırmaz.

## Ayarlar

Ayarlar, KAM'ın başladığı birimdeki `KAM/KAM.INI` metin dosyasındadır. BIOS bu dosyayı, içinde `KAM` veya `boot/KAM` dizini olan ilk bölümden, CD'de ise FAT açılış imajından alır. Aynı dosya UEFI'de ve BIOS'ta çalışır. Dosya en fazla 32768 bayt olabilir.

```ini
timeout 5
default 1

[linux]
label Linux sistemim
path \KAM\VMLINUZ
initrd \KAM\INITRD.IMG
cmdline root=/dev/sda2 ro

[chain]
label Başka bir bootloader
path \EFI\OTHER\LOADER.EFI

[iso]
label Canlı sistem
path \KAM\LIVE.ISO

[kernel]
label ELF kernel
path \KAM\KERNEL.ELF

[menu]
label Eski kernel'lar

[linux]
label Linux sistemim, önceki
path \KAM\VMLINUZ.OLD

[main]
```

`#` veya `;` ile başlayan satır yorumdur. KAM, tanımadığı bölümleri ve anahtarları yok sayar.

### Genel ayarlar

Bu satırlar ilk `[...]` satırından önce yazılır. Yalnızca parola satırları dosyanın her yerinde geçerlidir.

| Satır                                                                | Anlamı                                                                                                                               |
|----------------------------------------------------------------------|--------------------------------------------------------------------------------------------------------------------------------------|
| `timeout 5`                                                          | Varsayılan girdi başlayana kadar geçen saniye, en fazla 60. `0` girdiyi hemen başlatır. Satır yoksa süre 5 saniyedir.                |
| `default 1`                                                          | Ana menünün kendiliğinden başlayan satırı. Alt menü yazılırsa onun ilk girdisi başlar. `default saved` son başlatılan girdiyi seçer. |
| `recovery single nomodeset`                                          | Kurtarma girdilerinin seçenekleri                                                                                                    |
| `keyboard trq`                                                       | Parolalar için [klavye düzeni](#klavye-düzeni)                                                                                       |
| `unlock UUID`                                                        | Bir [şifreli diski](#şifreli-diskler) menüden önce açar. En fazla 8 satır yazılabilir.                                               |
| `background`, `text`, `selected_background`, `selected_text`, `logo` | [Renkler ve logo](#renkler-ve-logo)                                                                                                  |
| `password_salt`, `password_hash`                                     | [Parola](#parola)                                                                                                                    |

### Girdiler

| Bölüm      | Neyi başlatır                                                                                |
|------------|----------------------------------------------------------------------------------------------|
| `[linux]`  | Bir Linux kernel'ı                                                                           |
| `[chain]`  | Bir `.EFI` programı, yalnızca UEFI'de                                                        |
| `[iso]`    | Bir [ISO dosyası](#iso-dosyaları)                                                            |
| `[kernel]` | KAM protokolünü kullanan bir ELF64 kernel, Secure Boot açıkken başlamaz                      |
| `[menu]`   | Alt menü açar: altındaki girdiler, sonraki `[menu]` veya `[main]` satırına kadar oraya girer |
| `[main]`   | Buradan sonraki girdiler yeniden ana menüye girer                                            |

| Satır     | Anlamı                                                                                                     |
|-----------|------------------------------------------------------------------------------------------------------------|
| `label`   | Menüde görünen yazı                                                                                        |
| `path`    | Başlatılacak dosya. Bu satırı olmayan girdi gösterilmez.                                                   |
| `volume`  | Dosyaların bulunduğu bölümün UUID'si veya etiketi. Satır yoksa dosyalar `KAM.INI` dosyasının birimindedir. |
| `initrd`  | Linux kernel'ının initrd dosyası                                                                           |
| `cmdline` | Komut satırı, en fazla 4095 karakter. KAM, kernel'ın keseceği kadar uzun bir satırı reddeder.              |

Bir bölümün UUID'sini ve etiketini `lsblk -f` gösterir:

```ini
[linux]
label Debian
volume 15c26993-ac30-424a-9c4b-faec4434d234
path /vmlinuz
initrd /initrd.img
cmdline root=UUID=15c26993-ac30-424a-9c4b-faec4434d234 ro
```

KAM'ın kendi bulduğu girdiler ana menüde, `KAM.INI` girdilerinden sonra durur.

### Parola

Parola ayarlıysa KAM, parola yazılmadan hiçbir girdiyi başlatmaz. Parola satırlarını kaynak koddaki bu araçla üretin. Araç parolayı size sorar:

```sh
python3 tools/mkpasswd.py --timeout 5
```

- 1 ile 63 arasında ASCII karakter kullanın. Parola ekranı başka karakter (örneğin ş, ğ, ı) almaz. Yalnızca salt eklenmiş SHA-256 hash'i saklanır, parolanın kendisi hiçbir yere yazılmaz.
- Çalışamayacak bir parola ayarı (bozuk hash, yanlış yazılmış anahtar) açılışı bir mesajla durdurur. Okunamayan veya çok büyük bir `KAM.INI` de açılışı durdurur. Dosyayı başka bir sistemden düzeltin.
- `KAM.INI` dosyasının bölümüne yazabilen herkes parola satırlarını silebilir.

### Klavye düzeni

`keyboard` satırı, menü parolasında ve şifreli disk parolasında kullanılacak düzeni belirler:

| Satır                 | Düzen                  |
|-----------------------|------------------------|
| `us`                  | ABD, satır yoksa da bu |
| `trq`, `trf`          | Türkçe Q, Türkçe F     |
| `uk`                  | İngiltere              |
| `de`, `de-nodeadkeys` | Almanca                |
| `fr`, `fr-nodeadkeys` | Fransızca              |
| `es`, `es-nodeadkeys` | İspanyolca             |

`kam-install` düzeni Linux'tan alır ve bu satırı yazar. Satır zaten varsa ona dokunmaz. Parola ekranı düzeni gösterir, Tab tuşu düzeni o açılış için değiştirir. Komut satırı düzenleyicisi ABD düzenini kullanır.

- UEFI firmware'i her tuşu bildirmez. UEFI'de rakamları sayı tuş takımından değil, harflerin üstündeki sıradan yazın. Sol Shift tuşunun yanındaki tuş (birçok klavyede `<` ve `>`) çalışmaz. Bu iki karakter için Tab ile ABD düzenine geçin.
- BIOS'ta sol Shift tuşunun yanındaki tuş, AltGr ile birlikte karakter vermez. Bazı BIOS'lar USB klavyede bu tuşu hiç bildirmez. Bu durumda da Tab ile ABD düzenine geçin.
- UEFI, seri hattan gelen karakterleri olduğu gibi alır. BIOS'ta seri hat ABD klavyesi sayılır. Bu yüzden Tab ile ABD düzenine geçin.

### Renkler ve logo

```ini
background #181c28
text #d8dce8
selected_background #f0a840
selected_text #000000
logo \KAM\LOGO.BMP
```

Bu satırların hepsi isteğe bağlıdır. `background` arka planın, `text` yazının, `selected_background` ve `selected_text` seçili satırın rengidir. KAM, yazılmayan renklerin yerine okunabilir renkler seçer. Logo, sıkıştırması olmayan 24 veya 32 bit bir BMP resmidir ve `KAM.INI` dosyasının bölümünde durur. Ekrana sığmayan logo gösterilmez. BIOS'ta menü, 16 metin renginden en yakın olanlarını kullanır ve logo göstermez.

## Linux sistemlerinin girdileri

KAM her açılışta, okuyabildiği bütün bölümlerden şu dosyaları okur:

- `/loader/entries/*.conf`; bu dizin yoksa `/boot/loader/entries/*.conf`. Örneğin Fedora her kernel için böyle bir dosya yazar.
- `/EFI/Linux/*.efi` (veya `/boot/EFI/Linux/*.efi`): kernel, initrd ve komut satırı tek dosyadadır. Yalnızca UEFI'de çalışır.

Bu girdiler `KAM.INI` girdilerinden sonra gelir. `KAM.INI` yoksa ilki varsayılan girdidir. KAM'ın başladığı disk dışındaki disklerin bu tür girdileri menünün sonunda durur, bu yüzden takılan bir USB bellek varsayılan girdiyi değiştirmez.

- KAM başlatamayacağı girdiyi listelemez: başka bir mimari, `devicetree`, `profile`, ağ adresi veya BIOS'ta bir `.efi` dosyası.
- Dosya adındaki açılış sayacı tükenmiş girdi listenin sonuna gider. KAM sayacı değiştirmez.
- Girdide tek başına duran `$kernelopts` gibi bir sözcük değerini `grub2/grubenv` dosyasından alır. Sözcük içindeki `$` olduğu gibi kalır.

KAM, UEFI'de EFI ve veri bölümlerinde bulduğu `KERNEL.ELF`, `.EFI` ve `.ISO` dosyalarını da listeler. Linux bölümlerinde yalnızca kök dizine ve `/boot` dizinine bakar.

## Diskler ve dosya sistemleri

| Dosya sistemi    | KAM'ın okudukları                                                                                                      |
|------------------|------------------------------------------------------------------------------------------------------------------------|
| FAT              | 4 GB'a kadar dosyalar, uzun dosya adları                                                                               |
| ext2, ext3, ext4 | Dosyalar ve sembolik bağlantılar                                                                                       |
| XFS              | Dosyalar ve sembolik bağlantılar                                                                                       |
| btrfs            | Subvolume'ler, zlib, lzo veya zstd ile sıkıştırılmış dosyalar, birden çok disk: single, DUP, RAID 0, 1, 1C3, 1C4 ve 10 |
| NTFS             | Sıkıştırılmamış ve şifrelenmemiş dosyalar                                                                              |
| exFAT            | Dosyalar                                                                                                               |
| LVM              | İçinde bu dosya sistemlerinden biri olan linear ve striped logical volume'ler                                          |

- ext2, ext3, ext4, XFS ve btrfs'te dosya adlarında büyük/küçük harf ayrımı vardır.
- btrfs'te yol, birimin en üst düzeyinden başlar ve subvolume'ün adını içerir: `path /@/boot/vmlinuz`. KAM açılış girdilerini ve BIOS'ta `KAM.INI` dosyasını varsayılan subvolume'de, en üst düzeyde ve oradaki subvolume'lerde arar. Bunların altındaki snapshot'ların içine bakmaz.
- KAM yalnızca `BOOT.LOG` ve `STATE` dosyalarına yazar. XFS'e, btrfs'e, NTFS'e ve şifreli diske hiç yazmaz. Tek istisna Windows kurulumudur, bkz. [Windows kurulumu](#windows-kurulumu).

## Şifreli diskler

KAM, `cryptsetup` ile LUKS1 veya LUKS2 biçiminde şifrelenmiş bölümleri açar. Şifreleme yöntemi, yaygın olan `aes-xts-plain64` olmalıdır. Parola için PBKDF2, Argon2i ve Argon2id desteklenir.

- Her şifreli disk menüde bir satırdır: "Open the encrypted disk ...". KAM parolayı yalnızca bu satırı seçtiğinizde sorar. Disk açılınca içindeki kernel'lar menüye gelir.
- Diskin menüden önce açılması için `KAM.INI` dosyasında ilk `[...]` satırının üstüne bir satır yazın. UUID'yi `cryptsetup luksUUID` komutu gösterir:

  ```ini
  unlock 3f0c2a5e-6f0b-4c0e-9d55-0d6c6f1b7a10
  ```

  Üç deneme hakkınız vardır. Esc, diski açmadan menüye geçer. Bu diskin Linux girdileri, KAM'ın başladığı diskin girdileri gibi sıralanır.
- BIOS'lu bir bilgisayarda `KAM.INI` yalnızca şifreli bir diskteyse KAM parolayı hemen sorar.
- Linux parolayı bir kez daha sorar. KAM parolayı Linux'a aktarmaz.
- Parola ekranı [klavye düzenini](#klavye-düzeni) gösterir, Tab tuşu düzeni değiştirir. BIOS'lu bir bilgisayarda `KAM.INI` şifreli diskteyse `kam-install` düzeni açılış koduna yazar. Düzeni değiştirdikten sonra `sudo kam-install install` komutunu yeniden çalıştırın.
- LUKS2'nin olağan ayarlarında KAM, parolayı denetlemek için 1 GB'a kadar boş RAM ve her key slot için birkaç saniye ister (Apple M1 Max'te 3 saniye). `cryptsetup luksConvertKey` komutu bu maliyeti düşürebilir.
- KAM, kernel devralmadan önce anahtarları bellekten siler. UEFI firmware'i son basılan tuşları kendi belleğinde tutar, KAM bunları silemez.
- Şifreli bölümün içinde logical volume olabilir. Bunun tersi, yani şifrelenmiş bir logical volume açılmaz. Başlığı ayrı duran diskler, TPM gibi token'lar ve şifrelemesi o sırada değiştirilen diskler de desteklenmez.

## ISO dosyaları

KAM, UEFI'de ISO dosyalarını alışılmış yerlerde kendisi bulur. BIOS'ta veya başka bir yerdeki dosya için `KAM.INI` dosyasına bir girdi yazın:

```ini
[iso]
label Ubuntu 26.04
volume 1234-ABCD
path /iso/ubuntu-26.04.1-desktop-amd64.iso
```

### Canlı Linux sistemleri

ISO'yu KAM'ın okuyabildiği bir bölüme koyun. FAT 4 GB'tan büyük dosya kabul etmez, ext4 eder.

- ISO menüde tek satırdır. Seçtiğinizde ikinci bir menü ISO'nun kendi girdilerini gösterir, örneğin "Try or Install" ve "Safe graphics". Esc geri döner. Ana menünün geri sayımı burada da geçerlidir, süre dolunca ISO'nun varsayılan girdisi başlar. `e` tuşu seçenekleri değiştirir.
- KAM bu girdileri ISO'daki `boot/grub/loopback.cfg` dosyasından okur. Ubuntu 26.04, Debian 13 live, Fedora Workstation 44 ve Arch Linux ile denendi.
- KAM kernel'ı ve initrd dosyasını ISO'dan okur. Ardından canlı sistem ISO dosyasını kendisi arar. Bu yüzden ISO'nun yolunda boşluk veya tırnak olmamalı, disk şifreli olmamalıdır. Logical volume'deki ISO'yu Ubuntu ve Fedora bulur, Debian ve Arch bulamaz. btrfs'te dosya varsayılan subvolume'de olmalıdır.
- KAM, seçeneklerinde ISO'nun yeri yazmayan girdileri göstermez, çünkü o girdilerin sistemi dosyalarını bulamaz. Debian live ISO'sunun "Start installer" girdileri böyledir.

### Diğer ISO dosyaları

`loopback.cfg` içermeyen ISO yalnızca UEFI'de açılır. KAM onu RAM'e kopyalar, firmware'e CD sürücüsü olarak tanıtır ve içindeki varsayılan yükleyiciyi başlatır. Bunun için ISO boyutu kadar boş RAM ve RAM disk destekleyen bir firmware (UEFI 2.6) gerekir. Bazı kurulum programları dosyalarını böyle bir sürücüde bulamaz.

Secure Boot açıkken bilgisayarınızdaki shim, canlı ISO'daki kernel'ın üreticisini tanımayabilir. KAM bu durumda da aynı yolu kullanır.

### Windows kurulumu

KAM, UEFI'de Windows kurulumunu Microsoft'un sunduğu ISO dosyasından başlatır. Dosya değişmez ve RAM'e kopyalanmaz.

- ISO'yu NTFS veya exFAT bir bölüme koyun. Bu bölümü Windows'un da okuması gerekir. Bu yüzden ISO ext4, XFS, btrfs, logical volume veya şifreli disk üzerinde olamaz. FAT bölümünde de çalışmaz. Böyle bir durumda KAM bunu bir mesajla bildirir.
- KAM, bölümün kök dizinindeki ISO'yu kendisi bulur. Başka bir yerdeki dosya için `volume` ve `path` satırlı bir `[iso]` girdisi yazın.
- Kurulum disk sorduğunda ISO'nun bulunduğu diskteki boş alanı veya başka bir diski seçebilirsiniz. Kurulum, dosyalarını ISO'nun bölümünden okur. Bu yüzden KAM bölümü korur: Windows bölümün silinmesine ve biçimlendirilmesine izin vermez. Bunun için bölümün kök dizininde 2 MB'lık bir `KAM-LOCK.SYS` dosyası oluşturulur. Bu dosyayı kurulumdan sonra silebilirsiniz. Bölümde 2 MB boş yer yoksa koruma kurulamaz. Bu durumda ekranda bir uyarı görünür ve kurulum 30 saniye sonra başlar.
- Bu bölümü `diskpart` ile de silmeye çalışmayın. Windows silmeyi reddeder, ancak bu deneme ISO'nun bağlantısını keser ve kurulum başarısız olur. Bu durumda bilgisayarı yeniden başlatın.
- KAM, kuruluma yalnızca bellekte küçük bir program ekler. Bu program, Windows başladıktan sonra ISO'yu yeniden CD sürücüsü olarak bağlar. Ardından kurulum devam eder. Secure Boot açıkken de çalışır.
- x64 için Windows 11 26H2 ile QEMU'da denendi. Windows'u kendi yöntemiyle başlatan (içinde `winpeshl.ini` bulunan) değiştirilmiş ISO'lar reddedilir.

## Secure Boot

Secure Boot açık bilgisayarlar yalnızca imzalı programları başlatır. KAM bunun için shim kullanır: Microsoft'un imzaladığı bu küçük yükleyici KAM'ı başlatır, KAM ise sizin anahtarınızla imzalanır. Kurulu sistemlerde bunların hepsini `kam-install` yapar, bkz. [Secure Boot açık UEFI](#secure-boot-açık-uefi).

- KAM; sizin anahtarınızla, Microsoft'un anahtarıyla veya shim'inizin tanıdığı bir anahtarla imzalanmış dosyaları başlatır. Diğerlerini reddeder.
- Kendi kernel'larınızı ve `.EFI` programlarınızı şöyle imzalayın:

  ```sh
  osslsigncode sign -h sha256 -certs kam.crt -key kam.key -in vmlinuz -out vmlinuz.signed
  ```

- ELF dosyası imza taşımadığı için `[kernel]` girdileri Secure Boot açıkken başlamaz.
- `KAM.INI` ve initrd imzalı değildir. EFI bölümüne yazabilen herkes, kernel komut satırı dahil, bunları değiştirebilir.
- Bazı bilgisayarlarda önce firmware ayarlarından "Microsoft 3rd Party UEFI CA" seçeneğine izin vermeniz gerekir.

### Kendi anahtarınızla USB bellek

1. Anahtar üretin. `kam.key` dosyasını gizli ve deponun dışında tutun:

   ```sh
   openssl req -x509 -newkey rsa:2048 -nodes -sha256 -days 3650 \
     -subj "/CN=My KAM key" -keyout kam.key -out kam.crt
   ```

2. USB imajını derleyin. Derleme shim'i Debian'dan indirir ve SHA-256 değerini denetler:

   ```sh
   make usb-secboot-img SB_KEY=/yol/kam.key SB_CERT=/yol/kam.crt
   ```

3. `build/usb_secboot.img` dosyasını USB belleğe yazın ve bilgisayarı oradan başlatın. İlk açılışta `Security Violation` görünür. Enter'a, ardından 10 saniye içinde herhangi bir tuşa basın. Sırayla şunları seçin: Enroll key from disk, USB birimi, `kam-secure-boot.cer`, Continue, Yes, Reboot.

## Geliştirme

### Gereksinimler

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

`Makefile` içindeki varsayılan yollar Homebrew'a göredir. Linux'ta kendi yollarınızı yazın:

```sh
make test-all LLVM=/usr/bin \
  QEMU_X64_FW=/usr/share/OVMF/OVMF_CODE_4M.fd \
  QEMU_AA64_FW=/usr/share/AAVMF/AAVMF_CODE.fd
```

Paketler ve Secure Boot hedefleri, sürümü sabitlenmiş Debian ve Ubuntu paketlerini indirir ve SHA-256 değerlerini denetler.

### Derleme

| Komut                  | Sonuç                                                                                        |
|------------------------|----------------------------------------------------------------------------------------------|
| `make usb-img`         | `build/usb.img`, sürüm sayfasındaki USB imajı                                                |
| `make usb-secboot-img` | `build/usb_secboot.img`, sizin anahtarınızla imzalanır                                       |
| `make packages-deb`    | `build/packages` içinde `.deb` paketi ve tar.gz                                              |
| `make packages`        | Bunlara ek olarak `.rpm` paketi, `rpmbuild` gerekir                                          |
| `make licenses`        | `build/THIRD_PARTY_LICENSES.txt`, bir sürümdeki bütün üçüncü taraf kodların lisans metinleri |
| `make clean`           | `build` dizinini siler                                                                       |

Bu komutlar KAM'ı QEMU'da denetim yapmadan başlatır, menüyü kendiniz kullanabilirsiniz:

```sh
make run-bios
make run-x64
make run-aa64
```

### Testler

`make test-all`, `test-install` dışında tablodaki bütün testleri çalıştırır. Her hedef tek başına da çalışır. QEMU testleri gerçek firmware'i başlatır (x86_64'te SeaBIOS ve OVMF, AArch64'te EDK2) ve seri çıktıyı denetler. Bazıları ekran görüntüsünü de denetler.

<details>
<summary>Bütün test hedefleri</summary>

| Hedef(ler)                                                                                   | Kapsam                                                                                                                                                                                                              |
|----------------------------------------------------------------------------------------------|---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `unittest`                                                                                   | Ortak kodun host testleri (SHA-256, ELF yükleyicisi, `KAM.INI`, açılış girdileri, `loopback.cfg`, `STATE`, renkler, klavye düzenleri, disk parolası ekranı) ve imaj araçlarının testleri                            |
| `test-fs`                                                                                    | Host testi: `mke2fs` ile üretilen ext2/3/4 imajları ve Linux'un yazdığı XFS, btrfs, NTFS, exFAT, LVM ve LUKS imajları dosya dosya karşılaştırılır, bozuk imajlar AddressSanitizer altında denenir                   |
| `check-msvc`                                                                                 | UEFI kaynakları iki mimari için clang-cl ile derlenir                                                                                                                                                               |
| `check-install`                                                                              | `shellcheck` kurulum aracında sorun bulmaz                                                                                                                                                                          |
| `complexity`                                                                                 | Döngüsel karmaşıklığı 10'u aşan fonksiyon yoktur                                                                                                                                                                    |
| `test-x64`, `test-aa64`                                                                      | Varsayılan açılış test kernel'ına ulaşır                                                                                                                                                                            |
| `test-bios`                                                                                  | MBR, stage2'nin long mode'a geçişi, E820 haritası, ELF kernel                                                                                                                                                       |
| `test-chain-x64`, `test-chain-aa64`                                                          | `LoadImage` ve `StartImage` ile bir `.EFI` programı                                                                                                                                                                 |
| `test-config-x64`, `test-config-aa64`                                                        | `KAM.INI` etiketleri, süre, varsayılan girdi                                                                                                                                                                        |
| `test-linux-x64`, `test-linux-aa64`                                                          | Linux girdisi: komut satırı ve initrd kernel'a ulaşır                                                                                                                                                               |
| `test-longcmd-x64`                                                                           | Uzun komut satırı eksiksiz ulaşır, kernel'ın keseceği satır reddedilir                                                                                                                                              |
| `test-bigfile-x64`                                                                           | Uzun adlı ve 128 KB'tan büyük kernel dosyası                                                                                                                                                                        |
| `test-gop-x64`, `test-gop-aa64`                                                              | Başlık resmi ve çözünürlük satırı, ekran görüntüsüyle denetlenir                                                                                                                                                    |
| `test-nogop-x64`                                                                             | Ekran kartı olmadan açılış                                                                                                                                                                                          |
| `test-noacpi-aa64`                                                                           | ACPI tabloları olmadan açılış: yükleyici tahmini bir seri porta yazmaz                                                                                                                                              |
| `test-win-x64`                                                                               | Kurulu bir Windows'un tespiti                                                                                                                                                                                       |
| `test-multivol-x64`                                                                          | İkinci diskten açılış girdileri                                                                                                                                                                                     |
| `test-parts-x64`                                                                             | Veri bölümünden açılış girdileri                                                                                                                                                                                    |
| `test-otherloader-x64`                                                                       | Başka bir diskin varsayılan yükleyicisi (`BOOTX64.EFI`)                                                                                                                                                             |
| `test-menu-x64`, `test-menu-aa64`, `test-bios-menu`                                          | Ok tuşları, Enter ve alt menü                                                                                                                                                                                       |
| `test-fullmenu-x64`                                                                          | Ekrana sığmayan menü, taramada çok uzun dosya adları                                                                                                                                                                |
| `test-theme-x64`, `test-theme-aa64`, `test-bios-theme`                                       | Menü, `KAM.INI` içindeki renkleri ve logoyu gösterir ve titremez, ekran görüntüsüyle denetlenir; bozuk logo gösterilmez                                                                                             |
| `test-edit-x64`, `test-edit-aa64`, `test-bios-edit`                                          | Menüde komut satırını tek açılış için değiştirme, tek dosyalık kernel'ınki dahil                                                                                                                                    |
| `test-editpwd-x64`, `test-editpwd-aa64`                                                      | Parola düzenleyiciden önce sorulur ve tek açılış için geçerlidir                                                                                                                                                    |
| `test-pwd-x64`, `test-pwd-aa64`                                                              | Doğru parola açılır                                                                                                                                                                                                 |
| `test-pwddeny-x64`, `test-pwddeny-aa64`                                                      | Yanlış parola reddedilir                                                                                                                                                                                            |
| `test-pwdbad-x64`                                                                            | Bozuk parola hash'i açılışı durdurur                                                                                                                                                                                |
| `test-keys-x64`, `test-keys-aa64`, `test-bios-keys`                                          | Türkçe klavyede disk ve menü parolası, tuşlara yerlerine göre basılır: `KAM.INI` satırı, Tab, AltGr, Caps Lock                                                                                                      |
| `test-state-x64`, `test-state-aa64`, `test-bios-state`                                       | Son ve önceki girdi işaretlenir, `default saved`, kurtarma girdileri; BIOS'ta yalnızca `STATE` dosyasının sektörü değişir                                                                                           |
| `test-bios-stateext`, `test-bios-statedeny`, `test-statedeny-x64`, `test-statedeny-aa64`     | Aynısı, `STATE` ext4 üzerindeyken; `e2fsck` ile denetlenir. Parola girilmeden ve başka bir dosyaya yazılmaz                                                                                                         |
| `test-bootlog-x64`, `test-bootlog-aa64`                                                      | `BOOT.LOG` dosyasının boyutu ve yeri değişmez, kısa günlükte eski uzun günlükten yazı kalmaz, eski sürümün kısa dosyası bir kez büyür                                                                               |
| `test-bls-x64`, `test-bls-aa64`, `test-bios-bls`                                             | Yeni kernel KAM ayarı değişmeden varsayılan olur, birden çok initrd dosyası, tek dosyalık kernel, USB bellekteki girdi                                                                                              |
| `test-installed-x64`                                                                         | KAM, Linux kurulu bir diskin ESP'sinde kendi shim'inin yanında: menüde yalnızca başka sistem başlatan programlar görünür                                                                                            |
| `test-ext-x64`, `test-ext-aa64`                                                              | UUID ve etiketle seçilen ext4 bölümünden, sembolik bağlantılar üzerinden Linux açılışı                                                                                                                              |
| `test-fsboot-x64`, `test-fsboot-aa64`, `test-bios-fsboot`                                    | XFS bölümünden, btrfs subvolume'ünden ve logical volume'den Linux açılışı; BIOS'ta parolalı `KAM.INI` de oradan okunur                                                                                              |
| `test-subvol-x64`, `test-subvol-aa64`, `test-bios-subvol`                                    | btrfs subvolume'ündeki açılış girdisi `KAM.INI` olmadan bulunur                                                                                                                                                     |
| `test-twodisks-x64`, `test-twodisks-aa64`, `test-bios-twodisks`                              | İki diske şeritlenmiş btrfs biriminden Linux açılışı (BIOS'ta iki bölüm)                                                                                                                                            |
| `test-luks-x64`, `test-luks-aa64`, `test-bios-luks`                                          | Şifreli diskten kernel açılışı: doğru ve yanlış parola, menüden açılan disk; kernel devraldıktan sonra bellekte anahtar kalmaz                                                                                      |
| `test-live-x64`, `test-live-aa64`, `test-livefat-x64`, `test-livefat-aa64`, `test-bios-live` | ISO dosyasındaki canlı Linux sistemi: menüsü, varsayılan girdisi, satır düzenleme ve parola; ISO ext4'te ve FAT'te                                                                                                  |
| `test-iso-x64`, `test-iso-aa64`                                                              | Bir ISO dosyasının ISO9660 ve El Torito denetimi                                                                                                                                                                    |
| `test-isoboot-x64`                                                                           | ISO içindeki yükleyici RAM diskten başlar                                                                                                                                                                           |
| `test-isobig-x64`                                                                            | Boş RAM'den büyük ISO için mesaj gösterilir                                                                                                                                                                         |
| `test-winiso`, `test-winiso-x64`, `test-winiso-aa64`, `test-bios-winiso`                     | ISO dosyasındaki Windows kurulumu: değişen `boot.wim` wimlib ile denetlenir, NTFS'ten açılış, ext4'te, FAT'te ve BIOS'ta ret                                                                                        |
| `test-secboot-x64`, `test-secboot-aa64`                                                      | Secure Boot: shim, anahtar tanıtma, imzalı dosyalar başlar, imzasız ve ELF dosyaları başlamaz                                                                                                                       |
| `test-cd-bios`, `test-cd-efi`                                                                | El Torito CD açılışı, BIOS ve UEFI                                                                                                                                                                                  |
| `test-usb-bios`, `test-usb-efi`                                                              | USB bellek imajı açılışı, BIOS ve UEFI                                                                                                                                                                              |
| `test-bios-32bit`                                                                            | 64 bit desteklemeyen işlemcide mesaj gösterilir                                                                                                                                                                     |
| `test-bios-badaddr`                                                                          | BIOS, 1 MB altına veya RAM dışına yerleşen kernel'ı reddeder                                                                                                                                                        |
| `test-bios-highram`                                                                          | BIOS, 1 GB'ın ve 4 GB'ın üstüne yerleşen kernel'ları başlatır                                                                                                                                                       |
| `test-bios-bigmap`                                                                           | Çok fazla girdisi olan bellek haritası BIOS açılışını durdurur                                                                                                                                                      |
| `test-bios-config`, `test-bios-bigfile`                                                      | `KAM.INI` dosyasından BIOS menüsü, uzun adlı ve 128 KB'tan büyük kernel                                                                                                                                             |
| `test-bios-pwd`, `test-bios-pwdbad`                                                          | BIOS parolası: doğru, yanlış ve bozuk                                                                                                                                                                               |
| `test-bios-gpt`                                                                              | GUID bölüm tablolu diskten BIOS açılışı                                                                                                                                                                             |
| `test-bios-linux`                                                                            | BIOS'ta Linux: segmentler, açılış parametreleri, komut satırı ve initrd, 4 GB'ın altında ve üstünde                                                                                                                 |
| `test-bios-badlinux`                                                                         | BIOS, bir Linux girdisinin neden başlayamadığını bildirir                                                                                                                                                           |
| `test-bios-core`                                                                             | 64 KB'tan çok daha büyük BIOS ana programı; bozuk program açılışı durdurur                                                                                                                                          |
| `test-bios-cfgvol`                                                                           | BIOS, `KAM.INI` dosyasını yalnızca adı verilen birimden alır                                                                                                                                                        |
| `test-bios-home`                                                                             | BIOS, `/boot` bölümü olmayan sistemde `KAM.INI` dosyasını `boot/KAM` içinde bulur                                                                                                                                   |
| `test-bios-ext`, `test-bios-extpwd`                                                          | BIOS: kernel, `KAM.INI` ve parola ext bölümünden okunur                                                                                                                                                             |
| `test-install`                                                                               | `test-all` dışında: gerçek Debian 13 veya Ubuntu 26.04'e BIOS, UEFI ve Secure Boot'ta kurulum, KAM ile açılış, kaldırma, GRUB ile açılış. `IMAGE=` (ham bulut imajı) ve `PACKAGES=` ister (`tests/test_install.py`) |

</details>

Bu hedefler sizin verdiğiniz dosyaları başlatır. `test-all` içinde değildir:

```sh
make test-linux-real-bios KERNEL=vmlinuz-virt INITRD=initramfs-virt
make test-linux-real-x64 KERNEL=vmlinuz-virt INITRD=initramfs-virt
make test-linux-real-aa64 KERNEL=vmlinuz-virt INITRD=initramfs-virt
make test-live-real-x64 ISO=debian-live-13.8.0-amd64-standard.iso
make test-live-real-bios ISO=debian-live-13.8.0-amd64-standard.iso
```

`.github/workflows/ci.yaml`, her push ve pull request'te `ubuntu-latest` üzerinde `make test-all` çalıştırır. İkinci bir iş paketleri derler, `.deb` ve `.rpm` paketlerini kurar.

### Nasıl çalışır

- **UEFI:** Tek C kaynağı x86_64 ve AArch64 için derlenir. Linux kernel'ları EFI stub'larıyla başlar: komut satırı `LoadOptions` ile, initrd `LoadFile2` ile verilir. KAM, firmware'in okuyamadığı diskler için çalıştığı sürece kendi dosya sistemi sürücüsünü ekler.
- **BIOS:** 512 baytlık MBR, stage2'yi yükler. stage2, 16 bit real mode'dan 64 bit long mode'a geçer ve ana programı yükler. Disk okuma ve tuşlar BIOS üzerinden gider. Linux kernel'ları Linux'un 64 bit açılış protokolüyle başlar.
- **Ortak kod:** Ayarlar, menü, dosya sistemleri, şifreleme ve açılış girdileri ikisinde de aynı C kodudur. Diskteki hiçbir veriye güvenilmez: okuyucular her sayıyı denetler ve bozuk imajlarla test edilir.

### Kaynak kodun düzeni

| Yol            | İçerik                                                        |
|----------------|---------------------------------------------------------------|
| `include/kam/` | Başlık dosyaları                                              |
| `src/core/`    | UEFI ve BIOS'un ortak kodu                                    |
| `src/uefi/`    | UEFI programı, iki mimari tek kaynaktan                       |
| `src/bios/`    | BIOS için MBR, stage2 ve ana program                          |
| `src/windows/` | Windows kurulumunda ISO'yu bağlayan küçük program             |
| `src/kernel/`  | Test kernel'ı (ELF64)                                         |
| `src/linux/`   | Linux kernel'ı biçimindeki test programları                   |
| `linker/`      | Linker betikleri                                              |
| `install/`     | `kam-install`, kernel paketlerinin hook'u ve rpm spec dosyası |
| `tools/`       | Derleme ve test araçları, ek paket istemeyen Python           |
| `tests/`       | Host testleri, disk imajları ve kurulum testi                 |
| `third_party/` | Üçüncü taraf kodlar, bkz. [Lisans](#lisans)                   |
| `*.mk`         | `Makefile` dosyasının parçaları, her konu için bir tane       |

### Araçlar

| Araç                                              | Görevi                                                                                                                                                                                           |
|---------------------------------------------------|--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `mkpasswd.py`                                     | `KAM.INI` için parola satırlarını yazar                                                                                                                                                          |
| `mkesp.py`                                        | EFI bölümü imajı, isteğe bağlı veri bölümüyle, veya bölüm tablosu olmayan tek FAT birimi (`--superfloppy`)                                                                                       |
| `mkusb.py`                                        | BIOS ve UEFI için USB imajı. `--gpt`, BIOS boot bölümü olan bir GUID bölüm tablosu üretir. `--config-volume` ile BIOS, `KAM.INI` dosyasını yalnızca bu UUID'ye veya etikete sahip birimden alır. |
| `mkiso.py`                                        | BIOS ve UEFI için El Torito açılışlı ISO imajı                                                                                                                                                   |
| `mkstage2.py`                                     | BIOS yükleyicisinin parçalarını birleştirir ve ana programın checksum'ını yazar                                                                                                                  |
| `mkpkg.py`                                        | `.deb` paketi ve tar.gz                                                                                                                                                                          |
| `licenses.py`                                     | Üçüncü taraf kodların lisans metinlerini toplar                                                                                                                                                  |
| `fetchdeb.py`                                     | Sürümü sabitlenmiş bir Debian veya Ubuntu paketinden dosya çıkarır                                                                                                                               |
| `mklayouts.py`                                    | Klavye düzenlerini xkeyboard-config'ten üretir                                                                                                                                                   |
| `addpart.py`                                      | Bir dosya sistemi imajını disk imajına sonraki bölüm olarak ekler                                                                                                                                |
| `bin2h.py`                                        | Bir dosyayı C dizisi olarak yazar                                                                                                                                                                |
| `isoinfo.py`, `imgcheck.py`, `fatread.py`         | İmajların içeriğini gösterir ve denetler                                                                                                                                                         |
| `drive_boot.py`, `expect_boot.py`, `shot_boot.py` | Testler için QEMU'yu çalıştırır: çıktı bekler, tuşlara basar, ekran görüntüsü alır                                                                                                               |

## Lisans

MIT, bkz. `LICENSE`. Her sürümün değişiklikleri [CHANGELOG.md](CHANGELOG.md) dosyasındadır (İngilizce).

`third_party` dizininde zstd (BSD-3-Clause), zlib (zlib lisansı), BearSSL (MIT) ve Monocypher (BSD-2-Clause) kütüphanelerinin parçaları ile xkeyboard-config'in (MIT) klavye düzenleri bulunur. Her birinin kendi `LICENSE` dosyası vardır. Paketler, bütün üçüncü taraf kodların lisans metinlerini `THIRD_PARTY_LICENSES.txt` dosyasında içerir. Bu dosya sürüm sayfasında da bulunur.
