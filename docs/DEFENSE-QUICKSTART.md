# Сдача RespectOS · полная инструкция от терминала до StickS3

**Выбери маршрут. Не выполняй весь документ подряд.** Сценарий S04 работает в RAM. Сброс стирает загруженное ядро и приложения. В этой инструкции не нужны прошивка, запись банков, изменение eFuse, Secure Boot или Flash Encryption.

| Что сейчас на экране | С чего начать |
|---|---|
| DICE уже работает | [Показ за 2 минуты](#show). Никаких команд на ПК. |
| Терминал RespectOS после выхода из DICE | [Команды на устройстве](#terminal). Если есть `dice 598`, введи `/run dice`. |
| Ноутбук подготовлен, плату сбрасывали | [1](#start) → [3](#check) → [4](#boot) → [5](#restore). Это самый короткий путь без сети. |
| Нужно показать создание новой программы | [1](#start) → [2](#prepare) при необходимости → [3](#check) → [4](#boot) только если нет S04 → [6–9](#studio). |
| Чистый ПК | Начни с 1 и 2 заранее с интернетом. Архив DICE переносится отдельно. |

Обычные блоки `bash` вводи на ноутбуке (Ubuntu, Bash), команды с `/` в разделе 9 — на StickS3. Останавливайся при любой неожиданной ошибке. Не показывай ключ API на проекторе.

<a id="start"></a>

## 1. Открыть терминал и найти проект

Нажми **Ctrl+Alt+T**. Вставка — **Ctrl+Shift+V**. На этом ноутбуке репозиторий уже есть. Выполни в каждом новом терминале:

```bash
export PATH="$HOME/.local/bin:$PATH"
cd "$HOME/Desktop/RespectOS/RespectOS" && pwd && git status -sb
git log -1 --oneline
PORT=/dev/ttyACM0
ARCHIVE="$HOME/.local/state/respectos/studio-apps"
APP="$ARCHIVE/b6473fa9-bb29-4a9c-bdec-869414507b2b"
DICE_SHA=8d4e6c57fd06f94a77bff32e159ddd2f61bf261c3ccf8a321bc5764aa2762018
```

Ожидаемый каталог заканчивается на `RespectOS/RespectOS`. Если `cd` не удался, остановись. На другом ПК сначала перенеси актуальную локальную версию: коммиты могут ещё отсутствовать на удалённом сервере. На исходном ПК можно подготовить два файла для переноса вне Git:

```bash
git bundle create "$HOME/respectos.bundle" main
git bundle verify "$HOME/respectos.bundle"
tar -C "$ARCHIVE" -czf "$HOME/dice-demo.tar.gz" "${APP##*/}"
```

Файлы перенеси приватно в домашний каталог нового ПК. Только на новом ПК с пустым целевым каталогом:

```bash
mkdir -p "$HOME/Desktop/RespectOS"
git clone -b main "$HOME/respectos.bundle" "$HOME/Desktop/RespectOS/RespectOS"
mkdir -p -m 700 "$HOME/.local/state/respectos/studio-apps"
tar -xzkf "$HOME/dice-demo.tar.gz" -C "$HOME/.local/state/respectos/studio-apps"
```

Повтори первый блок. Без `dice-demo.tar.gz` можно создать другое приложение, но точный пакет с защиты из Git не восстановить.

<a id="prepare"></a>

## 2. Подготовить зависимости один раз, до сдачи

### 2.1. Что уже установлено

```bash
for tool in git make gcc awk python3 uv curl sha256sum lsusb fuser ss; do
  command -v "$tool" || printf 'Не найдено: %s\n' "$tool"
done
python3 --version
id -nG
"$HOME/.platformio/packages/toolchain-xtensa-esp32s3/bin/xtensa-esp32s3-elf-gcc" --version
```

На исходном ПК есть Python 3.12, `uv`, Xtensa GCC и доступ к `dialout`. На чистой Ubuntu нужны стандартные пакеты `git build-essential python3 python3-venv curl usbutils psmisc iproute2` и доступ к USB. Если их нет, попроси администратора подготовить ПК и войди заново после выдачи прав. Не меняй права на все USB-устройства. Если нет `uv` или кросс-компилятора, установи недостающее в домашний каталог:

```bash
# Только если нет uv:
python3 -m venv "$HOME/.venvs/respect-tools"
"$HOME/.venvs/respect-tools/bin/python" -m pip install uv
export PATH="$HOME/.venvs/respect-tools/bin:$PATH"
uv --version
```

При такой установке повторяй `export PATH="$HOME/.venvs/respect-tools/bin:$PATH"` в новых терминалах.

```bash
# Только если нет Xtensa GCC:
uv run --no-project --with platformio pio pkg install --global \
  --tool 'espressif/toolchain-xtensa-esp32s3@12.2.0+20230208'
"$HOME/.platformio/packages/toolchain-xtensa-esp32s3/bin/xtensa-esp32s3-elf-gcc" --version
```

### 2.2. Подготовить кэш ядра и тестов

```bash
unset UV_OFFLINE
make wasm3 hash
uv run --no-project --with esptool==4.9.0 python -m esptool version
uv run --no-project --with ziglang==0.13.0 python -m ziglang version
uv run --no-project --with wasmtime==30.0.0 python -c 'import wasmtime'
uv run --no-project --with wasmtime==30.0.0 --with pyserial==3.5 \
  python -B -c 'from server.device import install; import serial; print("RAM client OK")'
```

`make wasm3 hash` получает две зависимости из Git по закреплённым ревизиям. Не удаляй `build/wasm3`, `build/hash` или кэш `uv`: `UV_OFFLINE=1` ограничивает только uv, не Git. **Для восстановления архивного DICE больше ничего ставить не нужно** — переходи к разделу 3.

### 2.3. Только для браузера и новых сборок

```bash
uv run --no-project --with fastapi --with uvicorn --with httpx --with websockets \
  --with ziglang==0.13.0 --with wasmtime==30.0.0 --with pyserial==3.5 \
  python -B -c 'import fastapi, uvicorn, httpx, websockets, ziglang, wasmtime, serial; print("Studio OK")'
```

Для Studio нужен Node.js 22.13+ ветки 22 или 24+. На ноутбуке владельца `npm` не в PATH, но Node и `studio/node_modules` уже есть. Сначала проверь:

```bash
export PATH="$HOME/.cache/codex-runtimes/codex-primary-runtime/dependencies/node/bin:$PATH"
node --version
test -f studio/node_modules/vite/bin/vite.js && echo 'Vite найден'
```

Если нет Node или зависимостей, на чистом ПК установи Node 24 с npm (например, через уже установленный `nvm`), затем из корня проекта:

```bash
# Только при наличии nvm и отсутствии подходящего Node:
nvm install 24
nvm use 24
node --version && npm --version
# Только для новой установки: npm ci пересоздаёт node_modules.
npm --prefix studio ci --no-audit --no-fund
```

Для компиляции нового C, в том числе тестового `counter.c`, нужен работающий Docker с доступом текущего пользователя. Просмотр и установка архивного HYPE Docker не используют.

```bash
docker version
IMAGE='busybox@sha256:5b0da975d434fb4475a57a353c505122dffbe8b066b7414a3a4391e20bc41028'
docker image inspect "$IMAGE" --format '{{.Id}}' || docker pull "$IMAGE"
docker image inspect "$IMAGE" --format '{{.RepoDigests}}'
```

Сборщик не скачивает образ сам. При недоступном Docker переходи к архивному показу, не запускай сгенерированный C нативно на ноутбуке.

<a id="check"></a>

## 3. Репетиция на ПК без USB

Из корня проекта после раздела 1. До подключения к плате убедись, что есть всё для восстановления. Для новой генерации без архива пропусти только первый блок.

```bash
ls -lh "$APP"/{record.json,app.c,app.wasm,app.hype}
printf '%s  %s\n' "$DICE_SHA" "$APP/app.hype" | sha256sum -c -
wc -c "$APP/app.wasm" "$APP/app.hype"
python3 -m json.tool "$APP/record.json"
less "$APP/app.c"
```

Из `less` выход по `q`. Нужны `OK`, 598 и 838 байт. Если хеш отличается, **не устанавливай этот файл**.

```bash
UV_OFFLINE=1 make -j2 CARDKB2_POWER=1 STUDIO_S01=0 STORAGE_WRITE=0 STORAGE_OFFSET= \
  all test-image test-t02 test-shell test-lcd test-vm test-s02
sha256sum build/respect.bin
```

Эталон проверенного ядра: `92c7a45cb39828d666db6fd63b40b872168393047024ebcdd1fb9dc7084f4351`. При отличии не выдавай новую сборку за испытанную: проверь версию исходников, профиль и компилятор до загрузки.

```bash
build/test-s02 dice "$APP/app.hype"
```

Ожидается `OK SDK 0.3 dice: DICE, 100 rolls, all 6 faces/colors, counter reset, stop`. Это резервная демонстрация Wasm3 на ПК. Если DICE уже на плате — [переходи к показу](#show).

<a id="boot"></a>

## 4. Загрузить ядро в RAM, только если нужный сеанс потерян

**Этот раздел сбрасывает плату.** Для работающего S04 его пропусти. Для новой установки в работающем S04 выйди в пустую EN-строку клавишей `q` или удержанием A. Не подключай второе питание. Используй USB-кабель с данными, CardKB2 — через Grove. Не открывай одновременно miniterm, `make chat` или USB-мост.

```bash
lsusb -d 303a:1001
ls -l /dev/serial/by-id/
STICK='/dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_1C:E4:CB:63:A1:6C-if00'
PORT=$(realpath -e "$STICK")
printf 'Порт StickS3: %s\n' "$PORT"
test -c "$PORT" && test -r "$PORT" && test -w "$PORT" && echo 'Доступ к порту есть'
fuser -v "$PORT"
```

Ожидается исходный StickS3, обычно `/dev/ttyACM0`. Для свободного порта `fuser` ничего не печатает и может вернуть 1. При PID закрой соответствующий клиент в его терминале. Если путь отсутствует или права не подтверждены — стоп. Не выбирай случайную плату.

**Точка сброса.** Следующая команда переводит StickS3 в ROM для чтения MAC. Не выполнять на живой демонстрации.

```bash
uv run --offline --no-project --with esptool==4.9.0 python -m esptool \
  --chip esp32s3 --port "$STICK" --no-stub --after no_reset read_mac
```

Проверь `ESP32-S3-PICO-1`, ревизию `v0.2`, MAC **`1c:e4:cb:63:a1:6c`** и `Staying in bootloader`. При несовпадении не продолжать. После переподключения проверь путь ещё раз:

```bash
PORT=$(realpath -e "$STICK") && test -c "$PORT" && \
  UV_OFFLINE=1 make -s CARDKB2_POWER=1 STUDIO_S01=0 STORAGE_WRITE=0 STORAGE_OFFSET= \
  ram-shell PORT="$PORT"
```

Дождись завершения автоматической проверки, не нажимая клавиш. Нужны `RAM boot...`, `RespectOS: kernel entered`, `HEAP`, `LCD: 240x135 sent`, две строки `T02` с растущими числами, ответы `info`, `13` и приглашение `> `. Строки `ERR add`, `ERR color`, `ERR command` внутри самотеста ожидаемы. `Unexpected response`, `Incomplete RAM boot trace` или ошибка `make` — не успех. `ram-shell` завершает проверку и освобождает порт; это не интерактивный терминал.

**Выбери один путь:** раздел 5 — надёжный показ DICE, раздел 6 — показ через браузер. Не устанавливай второй раз поверх работающего приложения.

<a id="restore"></a>

## 5. Восстановить проверенный DICE без браузера, ключа и сети

После разделов 1, 3 и 4 либо в уже работающей свободной оболочке S04. Убедись, что `PORT` указывает на проверенный StickS3. Дождись пустой строки EN, не вводить ничего до завершения.

```bash
printf 'Пакет: %s\nУстройство: %s\n' "$APP/app.hype" "$PORT"
printf '%s  %s\n' "$DICE_SHA" "$APP/app.hype" | sha256sum -c - && \
  uv run --offline --no-project --with wasmtime==30.0.0 --with pyserial==3.5 \
  python -B -c 'from pathlib import Path; import sys
from server.device import install
install(sys.argv[1], Path(sys.argv[2]).read_bytes())
print("DICE: запуск подтверждён")' "$PORT" "$APP/app.hype"
```

Клиент проверяет пакет в Wasmtime, запрашивает инвентарь S04, при необходимости передаёт HYPE, сверяет ID, размер и внутреннюю сумму, затем запускает. Успех — сообщение `DICE: запуск подтверждён` и видимый LCD. [Перейти к показу](#show).

<a id="studio"></a>

## 6. Собрать интерфейс и запустить сервер · терминал №1

Старый процесс на 8765 запускался без установки, а прежний `studio/dist` не содержит панели RAM. Для нового показа сначала проверь порт. **Если показываешь только работающий DICE, сервер вообще не меняй.**

```bash
ss -ltnp 'sport = :8765'
```

Если видишь `LISTEN`, не запускай второй экземпляр. Для обновления останови **только свой** прежний сервер нажатием **Ctrl+C** в его окне, когда нет активных заданий. Проверь порт ещё раз. Архив останется на диске. Обнови интерфейс из корня проекта (на этом ноутбуке npm не требуется):

```bash
export PATH="$HOME/.cache/codex-runtimes/codex-primary-runtime/dependencies/node/bin:$PATH"
(
  cd studio &&
  node node_modules/typescript/bin/tsc --noEmit &&
  node node_modules/vite/bin/vite.js build --outDir dist
)
test -s studio/dist/index.html && echo 'Интерфейс собран'
```

Дождись успешного Vite `built`. В том же терминале задай функцию запуска. Она существует только в текущем Bash. Проверь `PORT` после раздела 1 или 4:

```bash
printf 'Порт установки: %s\n' "$PORT"
studio_run() {
  uv run --offline --no-project \
    --with fastapi --with uvicorn --with httpx --with websockets \
    --with ziglang==0.13.0 --with wasmtime==30.0.0 --with pyserial==3.5 \
    python -B -m server.studio "$@"
}
studio_run --help
```

В справке должен быть `--install-port`. **Выбери только один** режим ниже. `--port` не добавляй: это другой протокол, USB-мост S01, а не HTTP-порт.

### 6А. Архив без модели и без ключа

```bash
studio_run --apps fixture --install-port "$PORT"
```

В этом режиме можно установить прежний настоящий `dice` из архива. Кнопка «Собрать приложение» соберёт **пример counter.c**, а не новое приложение из описания. Не выдавай её за работающую модель.

### 6Б. Настоящая генерация через сторонний API

Нужен интернет и ключ CheapVibeCode. Вставь блок целиком. Когда терминал попросит ключ, вставь **только значение** и нажми Enter. Символы не отображаются. Не вставляй ключ в исходники, браузер, чат, историю команд или README.

```bash
(
  set +x
  read -rsp 'Ключ CheapVibeCode: ' STUDIO_API_KEY || exit 1
  printf '\n'
  test -n "$STUDIO_API_KEY" || exit 1
  export STUDIO_API_KEY
  studio_run --apps compatible --install-port "$PORT" \
    --api-url https://ru.cheapvibecode.ru/v1/chat/completions \
    --model gpt-6.2-sol --max-jobs 32 --max-output-tokens 16384
)
```

Ключ вводится в дочерней оболочке. `--offline` относится к установке зависимостей uv, запрос модели в режиме `compatible` остаётся сетевым и может быть платным. Оба режима слушают `http://127.0.0.1:8765`. Дождись `Uvicorn running` и оставь терминал №1 открытым.

## 7. Проверить API и создать приложение · терминал №2 и браузер

Открой вторую вкладку **Ctrl+Shift+T**. Эти команды не открывают USB и не вызывают модель:

```bash
BASE=http://127.0.0.1:8765
curl --noproxy '*' -fsS -H 'X-RespectOS-Studio: 1' "$BASE/studio/apps/config" | python3 -m json.tool
curl --noproxy '*' -fsS -H 'X-RespectOS-Studio: 1' "$BASE/studio/apps/device" | python3 -m json.tool
xdg-open "$BASE/"
```

Проверь `sdk: 0.3`, нужный `backend`, для реальной генерации — модель и `remaining` больше нуля. `enabled: true` означает, что установка включена, а не что USB уже проверен. В `packages` — до 20 пакетов ПК, не содержимое платы. Открывай именно `127.0.0.1`, а не `localhost`.

1. Перейди на **«Приложения»**, а не «Чат S01». Для архивного `dice` пропусти генерацию и переходи к разделу 8.
2. Для живой генерации в режиме `compatible` укажи новый ID, например `score_demo`. Допустимы 1–48 символов, первая буква `a–z`, далее также цифры и `_`. Имена `calc`, `snake`, `probe` зарезервированы. Не используй `dice` для новой версии поверх проверенной.
3. В «Описание приложения» вставь, например:

```text
Создай счётчик очков для RespectOS SDK 0.3. При старте покажи SCORE и 0.
Пробел увеличивает число на 2, r сбрасывает его в 0. При 10 и выше
меняй фон на тёмно-зелёный. Покажи подсказки SPACE +2 и R RESET.
Текст на экране только ASCII. На остальные клавиши ничего не делай.
```

4. Сверь адрес, модель, лимит. Отметь согласие на отправку описания. Нажми **«Сгенерировать C и собрать приложение»** один раз. После изменения текста или ID согласие нужно дать снова.
5. Дождись стадий «В очереди» → «Подготовка исходника C» → «Компиляция C → WASM» → «Проверка WASM» → «Упаковка HYPE» → **«Готово»**. Покажи размер, SHA-256 и ссылки «Скачать исходник C», «Скачать пакет HYPE». Это ещё не установка. Новый пример — задание для демонстрации, его поведение заранее не подтверждено.

## 8. Установить из Studio и проверить на плате

1. Плата должна быть в оболочке S04, обычная EN-строка пустая, не игра и не меню. При открытом DICE удерживай A или нажми `q` без Enter. Если нужен только DICE, оставь его открытым. Закрой miniterm.
2. В «Приложениях» найди **«Запуск приложений в RAM»** → **«Обновить список пакетов»**. Выбери `dice` с хешем из раздела 1 или новую готовую сборку. Сверяй не только имя, но и SHA-256.
3. Нажми **«Установить в RAM и запустить»**. Сверь `app_id`, `client_id`, SHA-256 в подтверждении. Нажми **«Подтвердить установку и запуск»** один раз. Не нажимай кнопок StickS3 до ответа.
4. Дождись подтверждения сервера. Проверь физический LCD и управление. Для `score_demo` ожидаются 0 → 2 → 4, после пяти бросков от нуля — 10 и новый фон, B → 0. Для DICE см. [показ](#show). Если результат не совпадает с заданием, не называй его успешным только по статусу `running`.

Для проверки нового пакета **на ПК** по `client_id` из панели в терминале №2:

```bash
cd "$HOME/Desktop/RespectOS/RespectOS"
read -rp 'UUID сборки (client_id): ' CID
if [[ "$CID" =~ ^[0-9a-f-]{36}$ ]]; then
  DIR="$HOME/.local/state/respectos/studio-apps/$CID"
  python3 -m json.tool "$DIR/record.json"
  sha256sum "$DIR/app.hype"
  wc -c "$DIR/app.wasm" "$DIR/app.hype"
  UV_OFFLINE=1 make test-s02 S02_PACKAGE="$DIR/app.hype"
fi
```

`test-s02` проверяет запуск и пробные события, а не полное соответствие новому заданию. На сдаче надёжнее иметь уже проверенный `dice` в первом слоте. Всего два места по 4096 байт на HYPE. Конфликтующий пакет сервер не заменит.

<a id="terminal"></a>

## 9. Команды на самом StickS3 и завершение

Если приложение открыто, удерживай A или нажми `q` **без Enter**. В оболочке вводи каждую команду отдельно с Enter. На CardKB2 нужна EN-раскладка. Если клавиатуры нет, при свободном порте и без одновременной установки можно использовать терминал ноутбука:

```bash
uv run --offline --no-project --with wasmtime==30.0.0 --with pyserial==3.5 \
  python -m serial.tools.miniterm --echo --eol CR "$PORT" 115200
```

Вводи **в оболочке RespectOS, не в Bash**:

```text
/help
/info
/info 2
/info 3
/add 6 7
/echo RespectOS
/vmem
/studio-apps
```

Покажи модель платы и частоту, два счётчика задач (повтори `/info 2`), память, `13` и список RAM-пакетов. Если там `dice 598`, запусти:

```text
/run dice
```

Для нового счётчика вместо этого — `/run score_demo`. В приложении пробел, `r`, `q` без Enter. **Ctrl+]** закрывает miniterm на ПК. Не открывай его одновременно с установщиком. После показа останови только свой сервер в терминале №1 через **Ctrl+C**. Если ключ экспортировался вручную раньше, выполни `unset STUDIO_API_KEY`. Не вводи `/reboot` и `/halt` для выхода из приложения.

## 10. Если что-то пошло не так

| Симптом | Действие |
|---|---|
| `uv` не находит зависимости офлайн | Заранее при сети повтори раздел 2 теми же версиями и наборами `--with`. Не очищай кэш перед показом. |
| `Address already in use` | `ss -ltnp 'sport = :8765'`. Не запускай второй процесс. Останови свой прежний через Ctrl+C. |
| Нет панели RAM | Проверь свежую сборку `studio/dist`, обнови страницу Ctrl+Shift+R. Если `/device` даёт 404 — нужен новый сервер. |
| `INSTALL_DISABLED` или `enabled: false` | Запусти сервер по разделу 6 с `--install-port`, без `--port`. |
| `PROVIDER_*`, `COMPILE_FAILED`, `VALIDATION_FAILED` | Покажи реальный код ошибки. Не меняй провайдера и не отправляй повтор вслепую. Для сборки проверь Docker и образ, для сдачи выбери архивный пакет. |
| Обрыв при генерации | «Повторить проверку статуса» запрашивает статус, не создавая вторую платную заявку. После рестарта смотри архив. |
| `SERIAL_ERROR`, `DEVICE_BUSY` | Сверь путь, доступ, `fuser -v "$PORT"`. Дождись завершения текущей операции. |
| `DEVICE_NOT_S04` | Выйди из приложения, проверь EN, пустую строку, профиль без хранилища и S01. Не сбрасывай работающую демонстрацию. |
| `DEVICE_FULL`, `DEVICE_CONFLICT` | Покажи уже установленный пакет через `/studio-apps` и `/run dice`. Не затирай слот и не сбрасывай ядро ради повтора. |
| `DIGEST_MISMATCH`, `VERIFY_FAILED`, `RUN_REJECTED` | Не считать запуск подтверждённым. Сверь архив и экран. При сомнении — тест на ПК из раздела 3. |

<a id="show"></a>

## Сдача 28.12.2026 · DICE за 2 минуты

**Если на экране DICE, сразу показывай приложение. Не сбрасывай StickS3, не открывай USB-порт и не запускай сборку.** Для показа не нужны сеть, ключ API и повторная генерация. Оставь питание подключённым.

1. **Объясни задачу.** «Я задал в RespectOS Studio описание электронного кубика. Модель вернула исходник на C. На ноутбуке Zig собрал его в WebAssembly, Wasmtime проверил программу, затем сервер упаковал её в HYPE и передал по USB. На StickS3 код выполняет Wasm3 внутри моего ядра RespectOS».
2. **Покажи результат.** На LCD — `DICE`, грань 1–6 и `Rolls`. Коротко нажми **A** несколько раз: счётчик растёт на каждом броске. При смене грани меняется цвет фона. Повтор одной грани допустим. Коротко нажми **B**: счётчик обнуляется, грань остаётся. С CardKB2 в EN — пробел и `r` без Enter.
3. **Покажи доказательство.** Это заранее сгенерированный пакет, не новый запрос во время показа. Открой на ПК `app.c` из каталога ниже, покажи `app_start`, `app_event`, `draw` и `app_stop`. Сравни размеры: WASM — **598 байт**, HYPE с манифестом и контрольной суммой — **838 байт**. [Журнал генерации](TESTS.md#dice-live) и [запуск на плате](TESTS.md#s04-dice).
4. **Только в конце**, если нужен терминал, удерживай A или нажми `q`. В EN набери `/studio-apps` и Enter, затем `/run dice` и Enter. После выхода приложение остаётся в RAM, после сброса — нет. Без клавиатуры лучше оставить DICE на экране.

**Что проверено:** владелец подтвердил LCD, кнопки, смену граней, цвета и счётчика. Установку проверили через маршрут FastAPI с реальным USB, не через новую кнопку браузера. Работа DICE от аккумулятора без USB и сохранение после выключения не демонстрировались. Flash не записывали.

Резерв: [проверить архив и выполнить 100 бросков на ПК](#check) или [восстановить потерянный RAM-сеанс](#boot). Каталог `APP` задан в [разделе 1](#start).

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
