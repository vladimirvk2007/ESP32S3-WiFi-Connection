# Компіляція проекту

## На GitHub (автоматично)

Проект настроєний на автоматичну компіляцію при кожному `push` або створенні Pull Request.

### Як дістати прошивку з GitHub:

1. Перейдіть на вкладку **Actions** вашого репозиторію на GitHub
2. Виберіть останній успішний запуск (green checkmark ✅)
3. Прокрутіть вниз до розділу **Artifacts**
4. Завантажте артефакт **ESP32S3-firmware** 
5. Розпакуйте архів - отримаєте `firmware.bin`

### Як прошити скачаний бінарник:

Встановіть esptool:
```bash
pip install esptool
```

**Перший раз (нова дошка)** - прошийте всі три файли:
```bash
esptool.py -p COM3 -b 460800 write_flash \
  0x0 bootloader.bin \
  0x8000 partitions.bin \
  0x10000 firmware.bin
```

**Наступні разі** - тільки прошивка (швидше):
```bash
esptool.py -p COM3 -b 460800 write_flash 0x10000 firmware.bin
```

**Параметри:**
- `-p COM3` - COM-порт вашого пристрою (Windows: COM1-COM9, Linux: /dev/ttyUSB0)
- `-b 460800` - швидкість передачі
- `0x0, 0x8000, 0x10000` - адреси в пам'яті (точно як вказано!)

---

## Локально

### Вимоги

- Python 3.7+
- PlatformIO Core

### Встановлення

1. Встановіть Python з https://www.python.org/

2. Встановіть PlatformIO:
```bash
pip install platformio
```

### Компіляція

Для компіляції проекту виконайте:

```bash
platformio run --environment yd-esp32-s3-n16r8
```

### Прошивання пристрою

**Найпростіший спосіб** (підключіть ESP32-S3 через USB):

```bash
platformio run --environment yd-esp32-s3-n16r8 --target upload
```

Це скомпілює код та одразу прошие пристрій!

Якщо пристрій вже скомпільований:

```bash
platformio run --environment yd-esp32-s3-n16r8 --target upload --skip-upload-check
```

### Монітор послідовного порту

Для перегляду логів:

```bash
platformio device monitor --environment yd-esp32-s3-n16r8
```

## Структура проекту

- `src/main.cpp` - Основний код
- `src/led.h` - Заголовок для LED
- `platformio.ini` - Конфігурація проекту
- `.github/workflows/build.yml` - GitHub Actions workflow
