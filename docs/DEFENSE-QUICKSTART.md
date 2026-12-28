# Быстрый сценарий защиты RespectOS

## Сдача 28.12.2026 · DICE за 2 минуты

**Если на экране DICE, сразу показывай приложение. Не сбрасывай StickS3, не открывай USB-порт и не запускай сборку.** Для показа не нужны сеть, ключ API и повторная генерация. Оставь питание подключённым.

1. **Объясни задачу.** «Я задал в RespectOS Studio описание электронного кубика. Модель вернула исходник на C. На ноутбуке Zig собрал его в WebAssembly, Wasmtime проверил программу, затем сервер упаковал её в HYPE и передал по USB. На StickS3 код выполняет Wasm3 внутри моего ядра RespectOS».
2. **Покажи результат.** На LCD — `DICE`, грань 1–6 и `Rolls`. Коротко нажми **A** несколько раз: счётчик растёт на каждом броске. При смене грани меняется цвет фона. Повтор одной грани допустим. Коротко нажми **B**: счётчик обнуляется, грань остаётся. С CardKB2 в EN — пробел и `r` без Enter.
3. **Покажи доказательство.** Это заранее сгенерированный пакет, не новый запрос во время показа. Открой на ПК `app.c` из каталога ниже, покажи `app_start`, `app_event`, `draw` и `app_stop`. Сравни размеры: WASM — **598 байт**, HYPE с манифестом и контрольной суммой — **838 байт**. [Журнал генерации](TESTS.md#dice-live) и [запуск на плате](TESTS.md#s04-dice).
4. **Только в конце**, если нужен терминал, удерживай A или нажми `q`. В EN набери `/studio-apps` и Enter, затем `/run dice` и Enter. После выхода приложение остаётся в RAM, после сброса — нет. Без клавиатуры лучше оставить DICE на экране.

**Что проверено:** владелец подтвердил LCD, кнопки, смену граней, цвета и счётчика. Установку проверили через маршрут FastAPI с реальным USB, не через новую кнопку браузера. Работа DICE от аккумулятора без USB и сохранение после выключения не демонстрировались. Flash не записывали.

### Резерв на ноутбуке · без сети и без обращения к плате

Из корня проекта в Bash на ноутбуке с архивом Studio и кэшем инструментов:

```bash
APP="$HOME/.local/state/respectos/studio-apps/b6473fa9-bb29-4a9c-bdec-869414507b2b"
sha256sum "$APP/app.hype"
wc -c "$APP/app.wasm" "$APP/app.hype"
UV_OFFLINE=1 make build/test-s02 && build/test-s02 dice "$APP/app.hype"
```

Ожидаемый SHA-256 файла: `8d4e6c57fd06f94a77bff32e159ddd2f61bf261c3ccf8a321bc5764aa2762018`. При несовпадении не устанавливать. Тест проверяет 100 бросков в Wasm3 на ПК, не на LCD. Архив **не входит в Git**.

### Только если RAM-сеанс уже потерян

Сверь исходный StickS3, свободный `/dev/ttyACM0` и режим ROM по [HARDWARE](HARDWARE.md). Нужен прежний `APP` и проверенный пакет. Не запускай при занятом порте. После успешной загрузки дождись пустой строки EN и приглашения `> `, не нажимай кнопки во время передачи.

```bash
UV_OFFLINE=1 make -s CARDKB2_POWER=1 STUDIO_S01=0 STORAGE_WRITE=0 STORAGE_OFFSET= ram-shell PORT=/dev/ttyACM0
```

Только при успехе предыдущего шага (без `Error`) восстанови пакет локально, без повторного обращения к модели:

```bash
uv run --offline --no-project --with wasmtime==30.0.0 --with pyserial==3.5 \
  python -B -c 'from pathlib import Path; import hashlib, sys
from server.device import install
blob = Path(sys.argv[1]).read_bytes()
if hashlib.sha256(blob).hexdigest() != "8d4e6c57fd06f94a77bff32e159ddd2f61bf261c3ccf8a321bc5764aa2762018":
    sys.exit("Wrong DICE package")
install("/dev/ttyACM0", blob)
print("DICE: запуск подтверждён")' "$APP/app.hype"
```

Если нет ответа S04, проверь профиль, свободный порт и пустую строку EN. Не переходи к прошивке. При нехватке времени покажи резервный тест на ПК, прямо обозначив, где он выполнен.

**На этом текущая сдача завершена.**

<details>
<summary>Архив: отдельный сценарий CALC/SNAKE с записью банков Flash. Не выполнять для DICE; требуется отдельное разрешение.</summary>

## Жёсткие ограничения

- Ядро загружать только в RAM. Не выполнять `make flash`, `esptool write_flash` и другие команды прошивки ядра или таблиц разделов.
- Во время установки использовать `STORAGE_OFFSET=0x538000 STORAGE_WRITE=1`: разрешена только запись банков HYPE через API хранилища RespectOS.
- Не изменять eFuse, Secure Boot, Flash Encryption и другие защитные настройки. `get_security_info` только читает состояние.
- После сброса использовать тот же `STORAGE_OFFSET=0x538000`, но `STORAGE_WRITE=0`.
- Не обещать, что новая ОС загрузится после холодного старта: каждый запуск ядра в этом сценарии является RAM-загрузкой.
- Не запускать одновременно `make chat`, `server.studio`, miniterm или другой USB-клиент.
- Не выполнять `sudo`.

## 1. Сборка обычного профиля

Профиль: `STUDIO_S01=0`, `CARDKB2_POWER=1`. Хранилище HYPE разрешено по адресу `0x538000`; запись включается только на этапе установки:

```sh
cd ~/Desktop/RespectOS/RespectOS
export UV_OFFLINE=1
make -j2 STUDIO_S01=0 CARDKB2_POWER=1 \
  STORAGE_OFFSET=0x538000 STORAGE_WRITE=1 all
ls -l /dev/ttyACM*
fuser -v /dev/ttyACM0
```

Номер `/dev/ttyACM0` ниже заменить, если плата появилась под другим номером. Закрыть клиент, который держит порт, если его показал `fuser`.

## 2. Обязательная проверка платы в ROM

Все три команды обязательны. Они не записывают Flash:

```sh
uv run --no-project --with esptool==4.9.0 esptool.py \
  --chip esp32s3 --port /dev/ttyACM0 \
  --before usb_reset --after no_reset --no-stub read_mac

uv run --no-project --with esptool==4.9.0 esptool.py \
  --chip esp32s3 --port /dev/ttyACM0 \
  --before usb_reset --after no_reset --no-stub flash_id

uv run --no-project --with esptool==4.9.0 esptool.py \
  --chip esp32s3 --port /dev/ttyACM0 \
  --before usb_reset --after no_reset --no-stub get_security_info
```

Остановиться, если:

- MAC не совпадает с ожидаемой платой;
- порт изменился относительно проверенного;
- `flash_id` не соответствует ожидаемой плате или размеру Flash;
- `get_security_info` не выполнилась либо показывает неожиданное состояние защиты.

Не пытаться исправить защитное состояние. Только зафиксировать его и прекратить показ.

## 3. Полный приватный снимок Flash до записи

Снимок должен быть свежим, полным и находиться вне Git. Он может содержать личные данные и настройки, поэтому каталог создаётся с правами `0700` и не публикуется:

```sh
umask 077
SNAP_DIR="$HOME/respectos-defense-$(date +%Y%m%d-%H%M%S)"
mkdir "$SNAP_DIR"
FLASH_BEFORE="$SNAP_DIR/flash-before.bin"

uv run --no-project --with esptool==4.9.0 esptool.py \
  --chip esp32s3 --port /dev/ttyACM0 \
  --before usb_reset --after no_reset --no-stub \
  read_flash 0 ALL "$FLASH_BEFORE"

set -o pipefail
sha256sum "$FLASH_BEFORE" | tee "$SNAP_DIR/SHA256SUMS-before"

uv run --no-project --with esptool==4.9.0 esptool.py \
  --chip esp32s3 --port /dev/ttyACM0 \
  --before usb_reset --after no_reset --no-stub \
  verify_flash 0 "$FLASH_BEFORE"
```

`verify_flash` должен подтвердить, что прочитанный снимок совпадает с текущим содержимым Flash. При любой ошибке чтения, SHA-256 или проверки остановиться: не загружать ядро и не разрешать запись HYPE.

## 4. RAM-загрузка ядра с разрешением хранилища

После успешных проверок загрузить обычное ядро в RAM:

```sh
make STUDIO_S01=0 CARDKB2_POWER=1 \
  STORAGE_OFFSET=0x538000 STORAGE_WRITE=1 \
  ram-shell PORT=/dev/ttyACM0
```

Ожидаются `RespectOS: kernel entered`, `HEAP`, `LCD: 240x135 sent`, две строки `T02` и автоматические ответы shell. Эта команда загружает ядро в RAM; она не прошивает ядро по адресу загрузочного образа.

Если пользователь не входит в `dialout` в текущем сеансе, но состоит в группе, команды с USB можно обернуть в `sg dialout -c 'команда'`.

## 5. Ввод и локальные команды

1. Коротким нажатием **B** переключить раскладку и оставить **EN**.
2. Если CardKB2 не отвечает, выбрать I²C сочетанием `Fn + Sym + 1`. Ожидается одна белая вспышка. Запасной ввод — через `make chat` с ноутбука.
3. Вводить команды по одной:

```text
help
/info
/ps
/mem
add 6 7
color 10
color 99
echo RespectOS
/apps
/vmem
clear
```

`help` перечисляет встроенные команды; `/info` показывает плату, CPU и uptime; `/ps` (`info 2`) — две задачи и счётчики переключений; `/mem` (`info 3`) — системную кучу. `add 6 7` → `13` без приложения; `color 10` меняет палитру, `color 99` → `ERR color`; `echo` выводит текст, `clear` очищает терминал. `/apps` перечисляет установленные пакеты, `/vmem` показывает отдельную арену WASM.

## 6. Генерация калькулятора через USB

Нужны подготовленная модель, Docker и кэш зависимостей. Первый терминал:

```sh
UV_OFFLINE=1 make server
```

Второй терминал, только после освобождения USB-порта:

```sh
sg dialout -c 'UV_OFFLINE=1 make chat PORT=/dev/ttyACM0'
```

Оставить раскладку устройства EN. Вводить **в `make chat` на ноутбуке, не на CardKB2**, по одной строке, дожидаясь ответа:

```text
/ai 6 + 7 = 13 Создай калькулятор со сложением a и b
/yes
/calc 6 + 7
/ai 2 ^ 5 = 32 Добавь целочисленное возведение a в степень b
/yes
/calc 2 ^ 5
/calc 4 ^ 3
/calc -3 ^ 3
/calc 7 ^ 2
/apps
```

Ожидается:

```text
/calc 6 + 7  → 13
/calc 2 ^ 5  → 32
/calc 4 ^ 3  → 64
/calc -3 ^ 3 → -27
/calc 7 ^ 2  → 49
```

`^` означает **целочисленное `a^b`**, а не квадрат первого аргумента. Показатель `b` должен быть неотрицательным. Отрицательный показатель и целочисленное переполнение отвергаются; не показывать для них вычисленное число.

`/yes` подтверждает установку, `/no` отменяет её. Показать UUID, выражение модели и исходник в `~/.local/state/respectos/<UUID>/calc.c`. Qwen2.5-Coder 0.5B на ноутбуке генерирует **одно выражение C**, а не всё приложение. Сервер подставляет его в шаблон, Zig в изолированном контейнере собирает WASM, Wasmtime проверяет пример, а StickS3 выполняет HYPE в Wasm3.

При `STORAGE_WRITE=1` установка HYPE вызывает запись банка через ОС. Не выполнять прямую запись Flash из `esptool`.

Змейка необязательна. Если показывать:

```text
/ai snake Создай змейку, начальная координата X = 12
/yes
/snake
?
a
?
r
q
```

## 7. Локальная работа без сервера

Остановить только `make server` (`Ctrl+C`), не сбрасывая плату. С CardKB2 либо через оставшийся USB-клиент выполнить:

```text
/calc 6 + 7
/calc 2 ^ 5
/calc 4 ^ 3
/calc -3 ^ 3
/calc 7 ^ 2
/apps
/vmem
```

До сброса зафиксировать UUID, версии пакетов, ответы и состояние `/apps`. Отдельно показать, что отрицательный показатель и переполнение отвергаются, не подменяя ошибку числом.

Если offer, Studio или клиент всё ещё сообщает, что пакет находится «в RAM», считать эту формулировку неточной. Ответ клиента подтверждает только этап транспорта или установки и **не является доказательством сохранения**. Доказательство — только повторный запуск после сброса с `STORAGE_WRITE=0`, чтение `/apps` и выполнение пакета без API и повторной установки.

## 8. Проверка HTTP через Unix-сокет

Сервер `make server` использует сокет `~/.local/state/respectos/api.sock`:

```sh
SOCK="$HOME/.local/state/respectos/api.sock"

curl --unix-socket "$SOCK" http://localhost/openapi.json

curl --unix-socket "$SOCK" \
  -H 'Content-Type: application/json' \
  -d '{"prompt":"Создай калькулятор со сложением a и b","key":"+","a":6,"b":7,"expected":13}' \
  http://localhost/calc
```

Из ответа вручную взять `id`:

```sh
uuid='UUID из ответа POST /calc'
curl --unix-socket "$SOCK" "http://localhost/calc/$uuid" -o "/tmp/respectos-$uuid-calc.hype"
less "$HOME/.local/state/respectos/$uuid/calc.c"
```

`GET /calc/{UUID}` отдаёт HYPE-пакет. У этого API нет HTTP-маршрута исходника: C читается из каталога сборки.

Правка второй ревизии должна явно задавать новую семантику:

```sh
curl --unix-socket "$SOCK" \
  -H 'Content-Type: application/json' \
  -d "{\"prompt\":\"Добавь целочисленное возведение a в степень b\",\"parent\":\"$uuid\",\"key\":\"^\",\"a\":2,\"b\":5,\"expected\":32}" \
  http://localhost/calc
```

Не использовать прежний совет «Добавь возведение a в квадрат»: он задавал старую семантику `a*a`.

Змейка:

```sh
curl --unix-socket "$SOCK" \
  -H 'Content-Type: application/json' \
  -d '{"prompt":"Создай змейку, начальная координата X = 12"}' \
  http://localhost/snake
```

После получения её `id`:

```sh
snake_uuid='UUID из ответа POST /snake'
curl --unix-socket "$SOCK" "http://localhost/snake/$snake_uuid" -o "/tmp/respectos-$snake_uuid-snake.hype"
```

## 9. Сброс и обязательная read-only проверка

До сброса остановить сервер и все клиенты, которые больше не нужны. Зафиксировать `/apps`, UUID и ожидаемые результаты.

После сброса не запускать API, `make chat`, `tools.session`, не создавать новую сборку и не выполнять `/yes`. Снова загрузить то же обычное ядро в RAM, но запретить запись хранилища:

```sh
make STUDIO_S01=0 CARDKB2_POWER=1 \
  STORAGE_OFFSET=0x538000 STORAGE_WRITE=0 \
  ram-shell PORT=/dev/ttyACM0
```

После входа выполнить только локальную проверку:

```text
/apps
/calc 6 + 7
/calc 2 ^ 5
/calc 4 ^ 3
/calc -3 ^ 3
/calc 7 ^ 2
/vmem
```

Успех означает, что HYPE-банки, записанные ОС до сброса, прочитаны из Flash и пакеты выполняются без API и переустановки. Это не означает, что новое ядро записано во Flash или загружается холодно.

Остановиться и не заявлять о сохранении, если:

- `/apps` не содержит ожидаемые пакеты;
- UUID или версии отличаются;
- результаты не совпадают;
- пакет появился только после повторной передачи с ПК.

## 10. Снимок после записи HYPE

После успешной read-only проверки можно сохранить полное состояние Flash для разбора. Это не заменяет проверку `/apps` и не требуется для самого запуска приложений:

```sh
FLASH_AFTER="$SNAP_DIR/flash-after-hype.bin"

uv run --no-project --with esptool==4.9.0 esptool.py \
  --chip esp32s3 --port /dev/ttyACM0 \
  --before usb_reset --after no_reset --no-stub \
  read_flash 0 ALL "$FLASH_AFTER"

sha256sum "$FLASH_AFTER" | tee "$SNAP_DIR/SHA256SUMS-after"

uv run --no-project --with esptool==4.9.0 esptool.py \
  --chip esp32s3 --port /dev/ttyACM0 \
  --before usb_reset --after no_reset --no-stub \
  verify_flash 0 "$FLASH_AFTER"
```

SHA-256 до и после может различаться из-за намеренной записи HYPE. Не считать это ошибкой само по себе, но любое изменение вне области банков HYPE требует остановки и разбора. Снимки и контрольные суммы хранить только в приватном каталоге вне Git. Команды снимка переводят плату в ROM; для продолжения показа нужно снова выполнить RAM-загрузку с `STORAGE_OFFSET=0x538000 STORAGE_WRITE=0`.

## 11. Если нужен профиль Studio S01

Studio не входит в доказательство сохранения HYPE. Сначала проверить текущий S01 **до перезагрузки**. Если он жив, не сбрасывать плату и не открывать второй USB-клиент.

Если требуется новый запуск, сначала остановить текущий мост, повторить чтение MAC из ROM и загрузить S01 только в RAM:

```sh
uv run --no-project --with esptool==4.9.0 esptool.py \
  --chip esp32s3 --port /dev/ttyACM0 \
  --before usb_reset --after no_reset --no-stub read_mac

sg dialout -c 'UV_OFFLINE=1 make -s STUDIO_S01=1 CARDKB2_POWER=1 STORAGE_OFFSET= STORAGE_WRITE=0 ram-t02 PORT=/dev/ttyACM0'
```

Запустить один мост из подготовленного окружения:

```sh
/tmp/opencode/studio-tools/venv/bin/python -m server.studio --port /dev/ttyACM0
```

Открыть `http://127.0.0.1:8765/`, сверить шестизначный код, нажать Enter на CardKB2 и подтвердить в браузере; дождаться `paired` и готовности. Набрать на CardKB2 `/ai hello` и показать событие в Studio и `S01 OK #…` на LCD. Затем нажать «Отправить тестовый AI-запрос» в Studio и показать второй ответ. В DevTools → Network → WS виден `/studio/ws` и статус `shown`. В S01 используется только заглушка `stub`; `make chat` для этого профиля не запускать.

Показывать только фактически наблюдаемые состояния `paired`, ввод с CardKB2, ответ на LCD и запись в браузере. Вкладка приложений и сообщения Studio не являются доказательством сохранения во Flash.

## 12. Завершение показа

Зафиксировать отдельно:

- MAC, `flash_id` и прочитанное состояние `get_security_info`;
- пути приватных снимков и их SHA-256;
- результаты `verify_flash`;
- фактический USB-порт;
- UUID и версии HYPE-пакетов;
- наблюдаемые ответы до и после сброса;
- что ядро загружалось в RAM и не прошивалось;
- что после сброса чтение выполнялось с `STORAGE_OFFSET=0x538000 STORAGE_WRITE=0`;
- что API и переустановка не использовались при проверке сохранения.

Не делать вывод о холодной загрузке новой ОС по успешному чтению HYPE-банков.

## Историческая RAM-репетиция 25.12.2026

Этот раздел фиксирует прежний сценарий и больше не является текущей инструкцией. В нём пакеты находились только в RAM, а `^` означал квадрат первого аргумента.

- На ПК прошли `make ... all test-shell test-lcd`. На StickS3 rev 0.2, `/dev/ttyACM0`, `ram-shell` прошёл загрузку, диагностику 40 МГц, LCD, T02 и команды по USB. SHA-256 RAM-образа: `67b6ece20b2b24bd8f17d34252a8f0939f0d11b061324e6f0eb4ecd38be81f6d`.
- `UV_OFFLINE=1 make demo-chat PORT=/dev/ttyACM0` прошёл: неверный пример отклонён (422), модель дала `a + b` и `a * a`, отмена обновления сохранила рабочее сложение, повторное подтверждение установило квадрат. Змейка запустилась с X=12, проверены движение, перезапуск и выход.
- Через Unix-сокет отдельно проверены `GET /openapi.json`, `POST /calc`, `POST /snake` и оба скачивания HYPE (375 и 1681 байт).
- После остановки сервера повторены через `make chat`: `/calc 6 + 7` → `13`, `/calc 7 ^ 2` → `49`, `/calc -13 ^ 2` → `169`, `/vmem` → `Live: 0`. `tools.session` сверил те же пакеты как уже установленные. Calc 0.1.1: `20d4eb77-329f-4e8e-a72f-3eb64e63f567`; Snake 0.1.0: `b1e5c0b6-9cce-48d6-b579-8b2ef1c20703`. Плата оставлена с ними в RAM, серверы остановлены, USB свободен.
- CardKB2 ответила `0x5F ACK`; физические нажатия и вид LCD в этой репетиции не наблюдались. До перезагрузки Studio сообщала `pairing` и отклоняла тестовый запрос как `NOT_PAIRED`. Flash и настройки защиты не менялись.

Исторические результаты `7 ^ 2 → 49` и `-13 ^ 2 → 169` нельзя использовать для описания новой семантики `a^b`.

</details>
