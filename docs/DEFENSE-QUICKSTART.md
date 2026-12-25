# Быстрый сценарий защиты RespectOS

Основной показ: **RespectOS в RAM → команды с CardKB2 → генерация калькулятора на ноутбуке → выполнение на StickS3 без сервера**. Studio — дополнительный показ транспорта, а не той же генерации. Фактическая репетиция описана в конце.

**Если StickS3 остался включён после репетиции:** не загружай образ заново. Сразу введи на CardKB2 `/apps`, `/calc 6 + 7`, `/calc 7 ^ 2`, `/calc -13 ^ 2`. Для живой генерации затем переходи к шагу 2; можно снова показать HTTP-запрос из шага 4, вообще не трогая RAM-пакеты.

## Жёсткие ограничения

- Работать только с RAM: `STORAGE_OFFSET=` и `STORAGE_WRITE=0`.
- Не записывать Flash, eFuse, Secure Boot и Flash Encryption; только читать состояние.
- Не запускать одновременно `make chat`, `server.studio`, miniterm или другой USB-клиент.
- Не выполнять `reboot` до показа автономных вычислений: RAM-пакеты после сброса теряются.
- Перед новой RAM-загрузкой сначала проверить, жив ли текущий S01-сеанс.

## 1. Обычный профиль: ядро и приложения

Профиль: `STUDIO_S01=0`, `CARDKB2_POWER=1`, без хранилища и без записи.

На ноутбуке в Bash; остальные команды запускай из того же каталога. Номер `/dev/ttyACM0` во всех примерах замени, если плата появилась под другим номером:

```sh
cd ~/Desktop/RespectOS/RespectOS
export UV_OFFLINE=1
make -j2 STUDIO_S01=0 CARDKB2_POWER=1 STORAGE_OFFSET= STORAGE_WRITE=0 all
ls -l /dev/ttyACM*
fuser -v /dev/ttyACM0
```

Подключить CardKB2 к Grove, StickS3 — к ноутбуку USB-кабелем с передачей данных. Закрыть клиент, который держит порт (если `fuser` его показал). Следующая команда переводит плату в ROM-загрузчик и читает MAC, не записывая Flash:

```sh
uv run --no-project --with esptool==4.9.0 esptool.py \
  --chip esp32s3 --port /dev/ttyACM0 \
  --before usb_reset --after no_reset --no-stub read_mac
```

Сверить MAC с ожидаемой платой и повторно проверить номер порта, затем загрузить обычный RAM-профиль:

```sh
make STUDIO_S01=0 CARDKB2_POWER=1 STORAGE_OFFSET= STORAGE_WRITE=0 ram-shell PORT=/dev/ttyACM0
```

Ожидаются `RespectOS: kernel entered`, `HEAP`, `LCD: 240x135 sent`, две строки `T02` и автоматические ответы shell. Если пользователь не входит в `dialout` в текущем сеансе, но состоит в группе, можно обернуть команды с USB в `sg dialout -c 'команда'`.

### Ввод и локальные команды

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

`help` перечисляет встроенные команды; `/info` показывает плату, CPU и uptime; `/ps` (`info 2`) — две задачи и счётчики переключений; `/mem` (`info 3`) — системную кучу. `add 6 7` → `13` без приложения; `color 10` меняет палитру, `color 99` → `ERR color`; `echo` выводит текст, `clear` очищает терминал. `/apps` перечисляет установленные пакеты, `/vmem` показывает отдельную арену WASM. `reboot`/`halt` до конца показа не вводить.

## 2. Генерация калькулятора через USB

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
/ai 7 ^ 2 = 49 Добавь возведение a в квадрат
/yes
/calc 7 ^ 2
/apps
```

Ожидается:

```text
/calc 6 + 7  → 13
/calc 7 ^ 2  → 49
```

`/yes` подтверждает установку, `/no` отменяет её. Здесь `^` означает квадрат первого аргумента, а не произвольную степень. Показать UUID, выражение модели и исходник в `~/.local/state/respectos/<UUID>/calc.c`. Qwen2.5-Coder 0.5B на ноутбуке генерирует **одно выражение C**, а не всё приложение. Сервер подставляет его в шаблон, Zig в изолированном контейнере собирает WASM, Wasmtime проверяет пример, а StickS3 выполняет HYPE в Wasm3.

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

## 3. Локальная работа без сервера

Остановить только `make server` (`Ctrl+C`), не сбрасывая плату. С CardKB2 (либо через оставшийся USB-клиент, если клавиатура не отвечает) выполнить:

```text
/calc -13 ^ 2
```

Ожидается `169`. При установленной змейке можно повторить `/snake` и выйти клавишей `q`.

## 4. Проверка HTTP через Unix-сокет

Сервер `make server` использует сокет `~/.local/state/respectos/api.sock`.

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

Правка второй ревизии:

```sh
curl --unix-socket "$SOCK" \
  -H 'Content-Type: application/json' \
  -d "{\"prompt\":\"Добавь возведение a в квадрат\",\"parent\":\"$uuid\",\"key\":\"^\",\"a\":7,\"b\":2,\"expected\":49}" \
  http://localhost/calc
```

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

## 5. Возврат сохранённых HYPE в RAM

Использовать только UUID подтверждённых сборок, существующих на этом же ПК. Пакеты последней репетиции, включая квадрат:

- calc: `20d4eb77-329f-4e8e-a72f-3eb64e63f567`;
- snake: `b1e5c0b6-9cce-48d6-b579-8b2ef1c20703`.

После `ram-shell`, при свободном USB-порте и раскладке EN:

```sh
uv run --offline --no-project --with pyserial --with wasmtime==30.0.0 \
  python -m tools.session /dev/ttyACM0 \
  --calc 20d4eb77-329f-4e8e-a72f-3eb64e63f567 \
  --snake b1e5c0b6-9cce-48d6-b579-8b2ef1c20703
```

Без `--calc` и `--snake` команда только читает `/apps`. С UUID она проверяет пакеты и свободные RAM-слоты до передачи. Это восстановление программ, не состояния игры; API, модель и компилятор не нужны.

## 6. Если нужен профиль Studio S01

Сначала проверить текущий S01 **до перезагрузки**. Если он жив, не сбрасывать плату и не открывать второй USB-клиент.

Если требуется новый запуск, сначала остановить текущий мост, прочитать MAC из ROM и загрузить S01 только в RAM:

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

Открыть `http://127.0.0.1:8765/`, сверить шестизначный код, нажать Enter на CardKB2 и подтвердить в браузере; дождаться `paired` и готовности. Набрать на CardKB2 `/ai hello` и показать событие в Studio и `S01 OK #…` на LCD. Затем нажать «Отправить тестовый AI-запрос» в Studio и показать второй ответ. В DevTools → Network → WS виден `/studio/ws` и статус `shown`. Опционально: `/mode ai`, `hello`, `/mode local`. В S01 используется только заглушка `stub`; `make chat` для этого профиля не запускать. Вкладку приложений Studio не считать проверенной частью показа.

Показывать следует только фактически наблюдаемые состояния `paired`, ввод с CardKB2, ответ на LCD и запись в браузере. Не приписывать аппаратный результат по одному состоянию интерфейса.

## 7. Завершение показа

До любого сброса показать `/apps`, `/calc 6 + 7`, `/calc 7 ^ 2`, `/calc -13 ^ 2` и `/vmem`. Зафиксировать отдельно:

- ревизию и SHA-256 образа;
- фактический USB-порт и MAC;
- UUID сборок;
- наблюдаемые ответы LCD;
- состояние сервера и транспорта;
- что Flash и защитные настройки не изменялись.

Если плата уже перезагружена, RAM-установки считать потерянными и не выдавать их за сохранённые во Flash.

## Репетиция 25.12.2026

- На ПК прошли `make ... all test-shell test-lcd`. На StickS3 rev 0.2, `/dev/ttyACM0`, `ram-shell` прошёл загрузку, диагностику 40 МГц, LCD, T02 и команды по USB. SHA-256 RAM-образа: `67b6ece20b2b24bd8f17d34252a8f0939f0d11b061324e6f0eb4ecd38be81f6d`.
- `UV_OFFLINE=1 make demo-chat PORT=/dev/ttyACM0` прошёл: неверный пример отклонён (422), модель дала `a + b` и `a * a`, отмена обновления сохранила рабочее сложение, повторное подтверждение установило квадрат. Змейка запустилась с X=12, проверены движение, перезапуск и выход. Команда сама запускает и останавливает бэкенд: перед ней освободить USB и остановить отдельно запущенный сервер.
- Через Unix-сокет отдельно проверены `GET /openapi.json`, `POST /calc`, `POST /snake` и оба скачивания HYPE (375 и 1681 байт).
- После остановки сервера повторены через `make chat`: `/calc 6 + 7` → `13`, `/calc 7 ^ 2` → `49`, `/calc -13 ^ 2` → `169`, `/vmem` → `Live: 0`. `tools.session` сверил те же пакеты как уже установленные. Calc 0.1.1: `20d4eb77-329f-4e8e-a72f-3eb64e63f567`; Snake 0.1.0: `b1e5c0b6-9cce-48d6-b579-8b2ef1c20703`. Плата оставлена с ними в RAM, серверы остановлены, USB свободен.
- CardKB2 ответила `0x5F ACK`; физические нажатия и вид LCD в этой репетиции не наблюдались. До перезагрузки Studio сообщала `pairing` и отклоняла тестовый запрос как `NOT_PAIRED`. Новый S01-сеанс не запускался: рабочие RAM-приложения оставлены для защиты. Flash и настройки защиты не менялись.
