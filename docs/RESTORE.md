# Возврат UiFlow2 на исходный StickS3

Снимок от 20.12.2026 содержит всю Flash с адреса 0: загрузчик, разделы, приложения, настройки и личные данные. Хранить каталог `~/RespectOS-backups/` вне Git. Файл `StickS3-UiFlow2-20261220.bin` имеет размер 8 388 608 байт. eFuse не входят в снимок.

**Запрет владельца: не менять eFuse, Secure Boot и Flash Encryption.** Только чтение состояния. Не отключать проверки esptool. При несовпадении устройства, размера, состояния защиты или контрольной суммы остановиться.

## 1. Проверка без записи

Ubuntu, Bash, `uv`, доступ к `dialout`. Если группа добавлена недавно, запустить `newgrp dialout` в терминале. Подключить исходный StickS3 по USB, удерживать кнопку питания до мигания зелёного светодиода и отпустить. Выполнять команды в одном терминале.

```bash
cd "$HOME/RespectOS-backups" || exit 1
image=StickS3-UiFlow2-20261220.bin
sha256sum -c "$image.sha256" || exit 1
test "$(stat -c %s "$image")" = 8388608 || exit 1
uv run --no-project --with esptool==4.9.0 python -m serial.tools.list_ports -v 303a
```

Выбрать порт USB Serial/JTAG `303a:1001`. Ниже подставить его имя. Сверить MAC с локальным `RESTORE.md` рядом с копией. Ожидается ESP32-S3-PICO-1 v0.2, Flash 8MB, Secure Boot и Flash Encryption — `Disabled`, как на момент копирования.

```bash
port=/dev/ttyACM0
esp=(uv run --no-project --with esptool==4.9.0 esptool.py --chip esp32s3 --port "$port" --before usb_reset --after no_reset)
"${esp[@]}" --no-stub flash_id
"${esp[@]}" --no-stub get_security_info
```

## 2. Только для восстановления

**Следующая команда заменит всё содержимое Flash состоянием на 20.12.2026.** Более поздние данные будут потеряны. Сохранить их отдельно, если нужны. Не отключать USB до окончания проверки. Отдельно стирать Flash не требуется.

```bash
sha256sum -c "$image.sha256" || exit 1
"${esp[@]}" --baud 921600 write_flash --flash_mode keep --flash_freq keep --flash_size keep 0x0 "$image" || exit 1
"${esp[@]}" --baud 921600 verify_flash 0x0 "$image" || exit 1
```

После успешной сверки кратко нажать кнопку питания и проверить запуск UiFlow2. Если связь оборвалась, снова войти в режим загрузки, начать с пункта 1. При ошибке защиты остановиться.
