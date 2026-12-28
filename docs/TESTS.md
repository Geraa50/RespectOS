# Испытания и журнал результатов

[К содержанию](../README_RU.md) · [Критерии](SPECIFICATION.md) · [Репетиция](DEFENSE.md)

**Журнал пополняется по мере проверок. Актуальная сводка — 24.12.2026.** Пустой флажок означает отсутствие подтверждённого результата. Отмечать его только после проверки, с указанием версии и доказательства в журнале.

## Предварительная проверка инструментария · 20.12.2026

Ubuntu, исходная ревизия `5947a34`. Плата StickS3 не обнаружена в `lsusb`, портов `ttyACM*` и `ttyUSB*` нет. T01 остаётся открытым. Кросс-компилятор PlatformIO `espressif/toolchain-xtensa-esp32s3@12.2.0+20230208` собрал пустой объект (`xtensa-esp32s3-elf-gcc -ffreestanding -x c -c /dev/null -o probe.o`). Линковка и загрузка не проверены.

На ПК проверена цепочка C → WASM → Wasmtime. В пустом временном каталоге с файлом `probe.c`, содержащим `int add(int a,int b){return a+b;}`, выполнить:

```bash
uv run --no-project --with ziglang==0.13.0 python -m ziglang cc -target wasm32-freestanding -nostdlib -Wl,--no-entry -Wl,--export=add probe.c -o probe.wasm
uv run --no-project --with wasmtime==30.0.0 python -c 'import wasmtime as w; s=w.Store(); m=w.Module.from_file(s.engine,"probe.wasm"); print(m.imports,w.Instance(s,m,[]).exports(s)["add"](s,6,7))'
```

Наблюдение: `[] 13` (нет импортов, сумма верна). Это проверка компилятора, без SDK и пакета HYPE. Следующая проверка — модуль с `app_start`, `app_event`, `app_stop` и явно разрешённым импортом SDK.

## Сборка для StickS3 · 20.12.2026

Ubuntu, `make -B all test-image`: собраны два ELF без стандартных библиотек, 3 теста прошли (настоящий вложенный образ, усечения и порча каждого байта, неверные адреса и длины с корректной CRC). `esptool.py` 4.9.0 `image_info --version 2` подтвердил checksum и hash, размер 848 байт, вход загрузчика `0x4037804c`. По ELF ядро занимает `[0x40390000,0x40390020)`, `_start = 0x40390004`. Передача сегментов и сверка журнала проверены с имитацией порта.

Позже подключён StickS3 (UiFlow2, `303a:832b`), `/dev/ttyACM0`, `root:dialout`, режим 0660. `flash_id` остановился при открытии порта: `Permission denied`. Плата не перепрошивалась, журнал с неё не получен. После предоставления доступа — [проверка в RAM](KERNEL.md), затем отдельная проверка T01.

<a id="ram-boot"></a>

## Запуск в RAM на StickS3 · 20.12.2026

Образ из `4995974`, SHA-256 файла `build/respect.bin`: `751a3c21c4bcdc492297495cf8c2dc4c82498241c40a13a1c227586bcfb52339`. После добавления пользователя в `dialout` и перехода в ROM (`303a:1001`) esptool 4.9.0 определил ESP32-S3-PICO-1 v0.2, Flash 8 МБ, PSRAM 8 МБ. Команда `sg dialout -c 'make ram PORT=/dev/ttyACM0'`.

Первый прогон: получены адреса и метка ядра, пропущена первая строка. После ограничения опережающего чтения SLIP в `tools/ram.py` и возврата в ROM через USB reset получен полный журнал:

```text
All segments done, executing at 4037804c
RespectOS: stage2 v1
40390000-40390020 entry=40390004
RespectOS: kernel entered
```

Первая строка от esptool, остальные от платы. Обе точки входа совпали с `_start` в `build/boot.elf.map` и `build/kernel.elf.map`. Код ядра вызвал функцию метки. UiFlow2 во Flash сохранён, холодный старт RespectOS (T01) не проверен.

## Резервная копия StickS3 · 20.12.2026

Ubuntu, ESP32-S3-PICO-1 v0.2, USB Serial/JTAG, esptool 4.9.0. `flash_id` подтвердил 8 МиБ. `read_flash --no-progress 0 0x800000` при 921600 бод прочитал 8 388 608 байт за 108,7 с. Повторное полное чтение в память через `read_flash(0, 8388608)` совпало побайтно. Начальный байт `0xe9`. `sha256sum -c` в закрытом каталоге вернул `OK`. [Восстановление](RESTORE.md) с записью не выполнялось.

Отдельная сверка с платой через `verify_flash 0x0` вернула `verify OK (digest matched)` для всех 8 МиБ.

## Пакет с импортами · 20.12.2026

Ubuntu, `make test-app`, Zig 0.13.0 и Wasmtime 30.0.0. Собраны `probe.wasm` (262 байта) и `probe.hype` (575 байт). Пройдены четыре теста: запуск, события и остановка с имитацией `respect.os_clear` и `respect.os_present`; отклонение повреждений контейнера; отказ при несовместимом манифесте; отказ при неверном импорте и типе аргумента. Код примера написан вручную, на StickS3 не устанавливался. T06 и T07 открыты.

## Подготовка T02 на ПК · 20.12.2026

`make all test-image test-t02 test-app`: прошли три проверки образа, проверка чередования стеков на C, две проверки разбора журнала и четыре проверки приложения. esptool 4.9.0 подтвердил checksum и hash образа 3424 байта. По дизассемблеру Xtensa `_start` ядра теперь `0x4039000c`, вектор `0x403905c0`, первая задача не содержит вызовов. На плате после сброса определился UiFlow2 (`303a:832b`). Для проверки нового образа нужен режим ROM и [запуск T02](KERNEL.md#проверка-t02-в-ram).

## T02 на StickS3 · 20.12.2026

StickS3 rev 0.2, `f0692e1`, SHA-256 `build/respect.bin`: `1691527a7cdd5b5b171537204bf9f02d30c8155ff98f177d0a3a7781538e1ee6`. ROM USB Serial/JTAG, `sg dialout -c 'make ram-t02 PORT=/dev/ttyACM0'`, код выхода 0.

```text
RespectOS: stage2 v1
40390000-403909c4 entry=4039000c
RespectOS: kernel entered
T02 00000011 00057e1c 0002df38
T02 00000021 000a5ffc 0005be51
```

Между переключениями 17 и 33 счётчик A вырос с 359964 до 679932, B — с 188216 до 376401. A не вызывает ОС, печатает только B. Единственный вызов `kernel_tick` — из обработчика CCOMPARE1. Вытеснение двух задач в RAM подтверждено.

## T03 · Проверка распределителя на StickS3 · 20.12.2026

`make all test-image test-t02 test-heap` прошёл на Ubuntu. `sg dialout -c 'make ram-heap PORT=/dev/ttyACM0'` на StickS3 rev 0.2 через USB Serial/JTAG, SHA-256 образа `98097afea50cd7eaf4bd550f3e05777a3e5056f0225aa70d80d89670ac000122`:

```text
40390000-40390cc4 entry=4039000c
RespectOS: kernel entered
HEAP 0000000a 00000800 00000000 00000ff0
T02 00000011 00057e1c 0002df38
T02 00000021 000a5ffc 0005be51
```

В 4096 байтах BSS изначально доступно 4080 байт после заголовка. В каждом из 10 циклов запрос 1800 байт не помещался до освобождения второго соседнего блока, после слияния помещался. Принудительная очистка владельца 1 вернула 1800 байт, данные владельца 2 сохранились. Пик первого — 2048 байт, остаток 0; после очистки обоих крупнейший блок снова 4080 байт. T03 остаётся открыт до десяти запусков и закрытий приложения с учётом его ресурсов.

## LCD · передача первого кадра · 20.12.2026

StickS3 rev 0.2, USB Serial/JTAG, SHA-256 образа `95e0d154a12f6acbac4246918c9fafa944e64a4803994bb934f6d021265ba7ea`. `make -j2 all test-lcd test-heap test-image test-t02` прошёл на Ubuntu. В первом аппаратном прогоне ошибка M5PM1. Добавлены ожидание SCL с тайм-аутом и до трёх попыток чтения ID. После пересборки `make all` и возврата в ROM команда `sg dialout -c 'make ram-lcd PORT=/dev/ttyACM0'` завершилась с кодом 0:

```text
40390000-40390ccc entry=4039000c
RespectOS: kernel entered
HEAP 0000000a 00000800 00000000 00000ff0
LCD: 240x135 sent
T02 00000011 00057e1c 0002df38
T02 00000021 000a5ffc 0005be51
```

Владелец подтвердил результат. На фотографии `Pasted image.png` (локально, вне Git) при USB справа видны четыре стороны рамки, все метки 1/2 и 3/4, прямой текст `RESPECT OS` и `RAM BOOT`. Ориентация и окно вывода приняты.

## USB-терминал · 20.12.2026

После переподключения повторно обнаружен исходный StickS3 rev 0.2 на `/dev/ttyACM0` (`303a:1001`). `make ram-lcd` повторил запуск `02077e5`. Для новой сборки прошли `make all test-shell test-image test-t02` на ПК, затем `sg dialout -c 'make ram-shell PORT=/dev/ttyACM0'` на плате. SHA-256 образа `388fedb962f7974afa335bdf1c3aa2761886cfd7f3b0480bfe73a5963a7081a7`, вход `0x40390018`. Повторены HEAP, отправка кадра и T02.

| Ввод по USB | Ответ StickS3 |
| --- | --- |
| `/info` | `RespectOS dev \| CPU=1 tasks=2 switches=0x00000025` |
| `add 6 7` | `13` |
| `/echo Приветя`, Backspace, Enter | `Привет` |
| `/add 2147483647 1` | `ERR add` |
| `info` | `RespectOS dev \| CPU=1 tasks=2 switches=0x0000002f` |

T04 и T05 частичные. Для приёмки нужны экранный терминал, раскладка и кнопки, полный `info`, `color`, `reboot`, `halt` и прогон всей таблицы. [Инструкция ручной проверки](HARDWARE.md#резервный-ввод-usb-serialjtag).

## Экранный терминал · 20.12.2026

`make -j2 all test-lcd test-shell test-t02 test-image` прошёл, включая захват полос экрана в памяти на ПК, проверку прокрутки, очистки и кириллицы. StickS3 rev 0.2, SHA-256 образа `447f4d07298ff15899501c9c46e938f382bd313caee4681c7c7884689e64d9f7`, `sg dialout -c 'make ram-shell PORT=/dev/ttyACM0'` успешно. Вход `0x40390018`, счётчик переключений между ответами `info` вырос с `0x6b` до `0xe3`. Повторно открыли USB без сброса: `clear` вернул ANSI-очистку, `help` — `help clear echo info add`, `add 6 7` — `13`, `echo Привет, мир!` — `Привет, мир!`. Нужна визуальная сверка именно терминала на LCD. Раскладка и кнопки не проверены, T04 открыт.

Визуальная проверка `6185b9d`: на фото владельца видны история `help`, `add 6 7`, ответ `13`, команда и ответ `Привет, мир!`. Владелец отдельно подтвердил на самом LCD читаемость засвеченных на снимке областей: `RespectOS` слева, `USB | RAM` справа, `>` и курсор `_` внизу.

<a id="s02-s03-pc"></a>

## P0/S02–S03 · ПК · 28.12.2026

- `make -s -j2 STUDIO_S01=0 STORAGE_OFFSET= STORAGE_WRITE=0 all test-s02 test-vm test-shell` — OK, включая проверку разных ID, отказ без замены и `counter` (443 байта WASM). `make -f tests/storage_vm.mk test-storage-vm` — регрессия старых пакетов на host с Wasm3 прошла.
- `RESPECT_TEST_DOCKER=1 RESPECT_TEST_WASM3=1 make test-studio-apps` после сборки стенда `build/test-s02`: 24/24 (локальный Python 3.12 с установленными зависимостями через `APPS_PYTHON`, локальный Docker). Отдельно `make test-studio-wasm3`: FastAPI TestClient → Chat Completions **с подменённым HTTP-ответом** → полный C `lamp_switch` 558 байт → Docker/Zig → WASM 432 байта → Wasmtime → скачанный HYPE 686 байт → Wasm3, события `+ - r`, выход. Не запрос к модели.
- Studio: 25 тестов, TypeScript и Vite прошли. Playwright не выполнен (нет Chromium), в общей серверной регрессии нет Uvicorn для `test_cli_probe_opt_in`; однократно наблюдался `CancelledError` в WebSocket-тесте, не повторился при общем прогоне. Повторить `make test-studio-apps-live` с зависимостями и Chromium (fixture, без ключей). Реальная генерация и плата не проверялись.

<a id="dice-live"></a>

### S03 · реальная генерация dice · ПК · 28.12.2026

Владелец запустил генерацию через `ru.cheapvibecode.ru/v1/chat/completions`, модель по конфигурации `gpt-6.2-sol`. API: `queued → generating → compiling → validating → packaging → ready`, без ошибки. Хеши C и HYPE совпали с `record.json`. Скачанный через `/package` HYPE идентичен архиву (838 байт, SHA-256 `8d4e6c57fd06f94a77bff32e159ddd2f61bf261c3ccf8a321bc5764aa2762018`), вложенный WASM (598 байт) совпал с `app.wasm` и повторно прошёл Wasmtime.

```sh
make test-s02
build/test-s02 dice "$HOME/.local/state/respectos/studio-apps/b6473fa9-bb29-4a9c-bdec-869414507b2b/app.hype"
```

Host Wasm3: DICE, 100 пробелов, все 6 граней и соответствующие цвета, счётчик каждого броска, `r` обнуляет счётчик без изменения грани, stop — OK. Начальное состояние генератора фиксировано: последовательность при перезапуске повторяется. Не проверка LCD или ввода на StickS3.

<a id="s04-dice"></a>

### S04 · StickS3 · 28.12.2026

Исходный ESP32-S3-PICO-1 v0.2, USB 303a:1001, MAC сверён. `UV_OFFLINE=1 make -s CARDKB2_POWER=1 STUDIO_S01=0 STORAGE_WRITE=0 STORAGE_OFFSET= ram-shell PORT=/dev/ttyACM0` из ROM, SHA-256 `92c7a45cb39828d666db6fd63b40b872168393047024ebcdd1fb9dc7084f4351`. Поправлено ожидание `help` в tools/ram.py, повтор прошёл. При явном DTR/RTS=False наблюдалась потеря ответа. После повторной RAM-загрузки и со штатным открытием pyserial получен `S04 RAM 0.3` с пустым инвентарём, в том числе при повторном открытии порта.

Изолированный TestClient FastAPI с реальным архивом, без генерации: GET `/studio/apps/device` → `dice` выше, POST `/studio/apps/{client_id}/install` с SHA-256 и `run:true` → 200 `running`. Реальный USB, сверка ID, 598 байт WASM и внутреннего дайджеста после установки, подтверждение после render_app. Порт закрыт. Flash не записывали.

Владелец подтвердил на StickS3: DICE виден на LCD, A бросает кубик, меняются число, фон и счётчик, B сбрасывает счётчик. Отдельно осталось повторить без USB от аккумулятора. Удержание A или `q` — выход. После выхода `/run dice`, до сброса.

ПК: 61 тест сервера с Docker и Wasm3, после изменения открытия порта повторены 7 тестов `server.test_device`. Studio: 28 модульных и 10 Playwright с имитацией API. Браузер с физическим USB ещё не проверен: для этого нужен обновлённый сервер с `--install-port` и новый dist. Действующий сервер генерации не останавливали.

<a id="s01-pc"></a>

## P0/S01 · ПК · 25.12.2026

`main`, база `6f171ea` + рабочие изменения. Linux, uv offline с кешем, Node 22.22.0/npm 10.9.4 и Chromium из временного окружения. Команды из корня, после установки [зависимостей](../studio/README.md):

```sh
make -s test-rosp test-shell test-lcd rosp-host
UV_OFFLINE=1 make -s STUDIO_S01=1 CARDKB2_POWER=1 STORAGE_OFFSET= STORAGE_WRITE=0 all test-image test-t02
UV_OFFLINE=1 make -s test-studio
export STUDIO_PYTHON="$(uv run --offline --no-project --with fastapi --with uvicorn --with httpx --with websockets python -c 'import sys; print(sys.executable)')"
npm --prefix studio run test:e2e
npm --prefix studio run test:e2e:pty
npm --prefix studio run test:e2e:rosp-host
```

Пройдены C-тесты, сборка ESP32-S3, `test-image` и `test-t02` **на ПК**. SHA-256 `build/respect.bin`: `06f135be83ea18e3425e27167bec3e4ef9f7a08c5d391f26d7b44ad9020cc689`. Прошли 12 серверных, 6 модульных UI и 4 браузерных теста; предупреждения FastAPI/Starlette об устаревших API. На PTY проверены восстановление WS без повторной заявки и дедуп. Сквозной Chromium ↔ FastAPI ↔ PTY ↔ `rosp-host` проверил двойное подтверждение, `add 6 7` → `13` без заявки, отсутствие отправки до Enter, ответы `S01 OK #1` и `S01 OK #2` на виртуальном LCD и отдельные `shown` в том же сеансе. Не проверены физические CardKB2, USB после загрузчика, LCD и восстановление связи с платой. `/dev/ttyACM*` не найден; это не тайм-аут USB. Загрузки, Flash и GPT не было. Следующий шаг — [аппаратная приёмка с разрешения владельца](STUDIO-S01.md#интерфейс-запуска-и-приёмка).

## P0/S01 · StickS3 · 25.12.2026 · начало аппаратной проверки

С разрешения владельца, USB + CardKB2, без второго питания. `UV_OFFLINE=1 make -s STUDIO_S01=1 CARDKB2_POWER=1 STORAGE_OFFSET= STORAGE_WRITE=0 ram-t02 PORT=/dev/ttyACM0` — ROM загрузил в RAM образ с тем же SHA-256, что в S01 на ПК. Вход ядра `403b0018`, HEAP, `LCD: 240x135 sent`, T02 `0x11 → 0x21`. После освобождения порта `python -m server.studio --port /dev/ttyACM0` открыл порт, HTTP 200, WS `pairing`. Это предложение моста, не доказательство `ready` платы. Проверить код на LCD, двойное подтверждение и режим. Flash не записывали.

Владелец увидел код на LCD: предложение дошло до платы. После Enter на CardKB2 и попытки ввода сообщил `Offline: server unavailable`. Повторный снимок WS: `pairing`, режим неизвестен, записей в текущем сеансе нет. Строка из локального обработчика неизвестного ввода, не диагностика сервера. Не установлено, как именно редактор получил строку. Проверить оба подтверждения в одном 60-секундном окне, дождаться `paired`, затем проверить `/ai test` одной строкой.

Уточнение: владелец вводил `/ai test` одной строкой. После USB reset, повторной RAM-загрузки и перезапуска Studio владелец не увидел реакции на Enter; код сайта сменился. В мост и UI добавлены `snapshot.pairing` (ready, device_confirm, user_confirm, remaining_ms), повтор того же offer до confirm без продления срока. На ПК `UV_OFFLINE=1 make -s test-studio test-rosp` (14 серверных, 9 UI, C) и `npm --prefix studio run test:e2e:rosp-host` прошли. На плате без нового сброса, после перезапуска только моста, наблюдался переход `ready=false → true` за первые 4,2 с, оба подтверждения на момент замера отсутствовали. Двусторонний HELLO подтверждён, Enter ещё нет.

S01 · CardKB2: при `ready=true`, без `device_confirm`, владелец подтвердил реакцию Fn. Мост остановлен, без сброса платы на `/dev/ttyACM0` отправлено пять отдельных `0x1e` с интервалом 450 мс. Все пять ответов ядра — `CardKB2: 0x5F error`. Это ошибка чтения, не доказанный NACK или дефект Enter. Мост снова запущен. Проверить режим I²C по T04 (`Fn + Sym + 1`, одна белая вспышка), затем повторить диагностику без второго владельца USB. Flash не трогали.

После `Fn + Sym + 1` владелец подтвердил белую вспышку. В той же RAM-сессии, остановив мост, повторили пять `0x1e` через 450 мс: **5/5 `CardKB2: 0x5F ACK`**. Мост вновь запущен. Чтение успешно, но даже нулевой байт без нажатия даёт ACK. На ПК `make -s test-rosp test-shell` прошёл. В S01 `studio_key` передаёт клавишу CardKB2 сначала `rosp_card_key`, в `ROSP_WAIT_KEY` до редактора она не доходит. На плате осталось проверить `device_confirm` и ввод команды после `paired`.

S01 · первая физическая команда: WS `paired`, `LOCAL`, список заявок пуст. Владелец получил `13` на `add 6 7`, затем не видит ввод следующей строки. Сеанс не перезапускали. `make -s test-rosp test-shell test-lcd` прошёл на ПК, включая новый тест `cardkb2_after_pairing` с повторной командой, стиранием и `/ai test` с имитацией исправной шины и после ошибки чтения. Физическая причина не установлена. Для проверки задачи терминала и принудительной перерисовки ввода отправить тест из браузера, сопоставить `shown`, ответ LCD и строку ввода.

S01 · физический ответ из Studio подтверждён: в том же сеансе владелец не увидел набранные на CardKB2 `abc` ни до, ни после вывода `S01 OK #2` на LCD. Через `/studio/ws` проверен снимок `paired`, `LOCAL`, запись `id=2`, `source=browser`, `state=shown`. Значит, задача терминала обработала запрос и вызвала `screen_flush` с текущей строкой. Это не доказывает исправность опроса CardKB2. После сбоя `0x1e` не отправляли, мост не перезапускали. Следующий тест — повторный выбор I²C на CardKB2 без перезапуска StickS3, проверить видимость одной буквы до Enter. Направление CardKB2 → Studio и USB-resume ещё не приняты.

После повторного `Fn + Sym + 1` без перезапуска платы и моста владелец видит буквы в строке ввода и отправку строки по Enter. WS по-прежнему `paired LOCAL`, только `browser #2 shown`. Причина пропажи ввода не установлена. Далее — `/ai test` с CardKB2, затем ещё одна локальная команда без переключения режима клавиатуры.

S01 · оба направления на StickS3 подтверждены. Владелец подтвердил `/ai test` → текст в Studio и `S01 OK #1` на LCD, затем `add 10 20` → `30`. Повторная проверка `/studio/ws`: `paired LOCAL`, `browser #2 shown` и `cardkb2 #1 shown` с `backend=stub`, оба в текущем сеансе. SHA-256 RAM-образа не изменился. Один успешный повтор не исключает дальнейших сбоев CardKB2. Остаются проверка неизвестного ввода LOCAL, `/ai Привет` с физической раскладкой, сопоставление USB/WS и USB-resume без повторного показа.

S01 · остановка при вводе на RU: по наблюдению владельца отображены четыре буквы, затем ни продолжение, ни Enter не сработали. Снимок WS `paired LOCAL`, только #2 и #1 `shown`, новой заявки нет. `make -s test-rosp test-shell test-lcd` на ПК прошёл: в `cardkb2_utf8_after_outage` после четырёх букв три ошибки имитации I²C сохраняют черновик, после восстановления оставшиеся буквы и Enter дают один запрос. `uv run --offline --no-project --with fastapi --with uvicorn --with httpx --with websockets python -B -m unittest server.test_studio` — 17 тестов, включая PTY для `--probe-cardkb2`. Реальный мост не менялся, причина сбоя не установлена. После согласования потери сопряжения остановить только текущий мост и запустить `python -m server.studio --port /dev/ttyACM0 --probe-cardkb2` в окружении Studio, без сброса платы и до смены режима клавиатуры. Сверить пять результатов до первого HELLO; ACK не доказывает получение клавиши.

S01 · продолжение RU: владелец сообщил о восстановлении ввода через `Fn + Sym + 1` и отправке. Снимок `paired LOCAL`: `cardkb2 #3 shown` в том же сеансе, что #1 и #2. Точный текст и визуальное подтверждение #3 отдельно не сверены. Неизвестно, что происходило на I²C в момент остановки.

Проверка обновлённой диагностики на ПК: `UV_OFFLINE=1 make -s test-studio test-rosp test-shell test-lcd` (22 серверных и 14 UI, C), `tsc --noEmit`, Vite build, Chromium `playwright test pty.spec.mjs` с отдельным `STUDIO_TEST_DIST` и PTY на `127.0.0.1:18765` прошли. Тест проверил один `0x1e`, ACK, отсутствие новой заявки, восстановление WS. Инструкция в `studio/README.md`.

Физическая связь: до замены моста его WS перешёл в `pairing` без кода с тремя статусами, затем в новое предложение с пустым списком. USB-resume **не подтверждён**. После этого остановлен прежний процесс и запущен обновлённый FastAPI `create_app('/dev/ttyACM0', probe_cardkb2=True)`. Пять окон диагностики: `ACK=0 error=0 not_polled=0 unknown=5`, HTTP 200, WS `pairing`, `ready=false`. Это не NACK. Команд сброса или загрузки не выполняли. Уточнить состояние LCD, наличие RAM-ядра и физическое переподключение. Проверка кнопки на плате возможна только после `paired`.

Повторная загрузка по просьбе владельца после тайм-аута resume: мост остановлен, USB reset в ROM, MAC исходной платы сверён, `UV_OFFLINE=1 make -s STUDIO_S01=1 CARDKB2_POWER=1 STORAGE_OFFSET= STORAGE_WRITE=0 ram-t02 PORT=/dev/ttyACM0`. SHA-256 прежний `06f135be83ea18e3425e27167bec3e4ef9f7a08c5d391f26d7b44ad9020cc689`, HEAP, LCD sent, T02 `0x11 → 0x21`. `python -m server.studio --port /dev/ttyACM0 --probe-cardkb2`: `ACK=5 error=0 not_polled=0 unknown=0`, HTTP 200, WS `ready=true`. Новый сеанс, не USB-resume. Flash не записывали.

S01 · сбой пойман на `06f135be…`: после начальных 5/5 ACK владелец сообщил об остановке клавиш и ошибке в Studio. В текущем `paired LOCAL` через `/studio/ws` выполнено пять `cardkb2.probe` с паузой 1,05 с после каждого ответа. Все пять — `cardkb2.result error` с тем же sid. После ПК-тестов ещё одна проба дала `error`. Ни мост, ни плату не перезапускали. Это отказ чтения, не установленный NACK, не доказательство неисправности клавиатуры или вытеснения.

Новый кандидат **только на ПК**: `UV_OFFLINE=1 make -s test-studio test-rosp test-shell test-lcd`, `UV_OFFLINE=1 make -s STUDIO_S01=1 CARDKB2_POWER=1 STORAGE_OFFSET= STORAGE_WRITE=0 all test-image test-t02`, `tsc --noEmit`, Vite в отдельный `STUDIO_TEST_DIST`, Chromium `playwright test pty.spec.mjs` на 18765 прошли (23 серверных, 16 UI, C и PTY с расширенной ошибкой и последующим ACK). SHA-256 `build/respect.bin` `1d53402dbadcaa7318aedf9ac5bb92d12cea360422bcb349fc1654e4736d06b7`. Нужны `npm --prefix studio run build`, новая RAM-загрузка и перезапуск моста с обновлённым кодом. Сравнить статусы до сбоя, во время него и после восстановления, не считать `preempted` доказательством причины.

Диагностический `1d53402d…` загружен на исходный StickS3 с разрешения владельца. До сброса старая версия вернула `ack`. Прошли `npm --prefix studio run build`, `make -s test-rosp test-shell test-lcd`. После освобождения порта, USB reset в ROM и сверки MAC: `UV_OFFLINE=1 make -s STUDIO_S01=1 CARDKB2_POWER=1 STORAGE_OFFSET= STORAGE_WRITE=0 ram-t02 PORT=/dev/ttyACM0` — хеш совпал, HEAP, LCD sent, T02 `0x11 → 0x21`. `python -m server.studio --port /dev/ttyACM0 --probe-cardkb2`: 5/5 ACK, HTTP 200, WS `ready=true`, ожидание подтверждений. Расширенную ошибку на плате ещё не наблюдали. Записи Flash не было.

S01 · на `1d53402d…` владелец при зависании получил `release → sda`, `preempted=false`. Через один работающий мост подтверждено тремя пробами подряд и ещё одной после ПК-тестов при `paired LOCAL`. Во время первого неудачного чтения счётчик смен задач не изменился. При NACK мастера SDA низкая, затем SDA низкая до START. Это не отсутствие ACK адреса. Источник удержания линии не установлен.

Кандидат S01 с восстановлением шины **только на ПК**: `ca6a9162e7987435e94a0d74d74f75e54b00c1e7ca0b3b73bcb88c1330237a29`. Прошли `make -s test-rosp test-shell test-lcd` (включая имитацию GPIO), `UV_OFFLINE=1 make -s STUDIO_S01=1 CARDKB2_POWER=1 STORAGE_OFFSET= STORAGE_WRITE=0 all test-image test-t02`, `npm --prefix studio test` (18), tsc, Vite в отдельный STUDIO_TEST_DIST и Chromium PTY 18765. В первом параллельном прогоне `test_origin_and_initial_snapshot` получил CancelledError при закрытии WS. После явного ожидания закрытия в тесте повторно прошли 25 серверных тестов параллельно с Chromium. Для платы: обновить UI и мост, загрузить кандидат только в RAM, при повторении ошибки до ручного переключения проверить счётчики и повторить ввод. Рост verified вместе с возобновлением ввода без Fn — критерий восстановления. Без зарегистрированной попытки результат не установлен. Сверять также пропуски и дубли символов.

Физический запуск `ca6a9162…` с согласия владельца. Перед сбросом на старом образе `release → sda`, `preempted=false`. Прошли `npm --prefix studio run build`, `make -s test-rosp test-shell test-lcd`. Освобождён порт, USB reset в ROM, MAC сверён, `UV_OFFLINE=1 make -s STUDIO_S01=1 CARDKB2_POWER=1 STORAGE_OFFSET= STORAGE_WRITE=0 ram-t02 PORT=/dev/ttyACM0`, SHA-256 совпал. HEAP, LCD sent, T02 `0x11 → 0x21`. До HELLO через `Bridge.connect(defer_session=True)` пять `0x1e` через 450 мс: `unknown`, затем четыре `ACK clear 1 1` (одна попытка, не четыре). После освобождения порта `python -m server.studio --port /dev/ttyACM0`: HTTP 200, WS `ready=true`. Подтверждено успешное чтение после очистки, не доставка символов. Проверить ввод и повторное восстановление без сброса. Flash не записывали.

## T04 · CardKB2 · 25.12.2026

На ПК прошли `make -s all test-t02 test-shell test-lcd test-t01-host` и `make -s STORAGE_OFFSET=0x538000 STORAGE_WRITE=1 all test-t01-host`. `tests/cardkb2.c` подаёт коды в редактор без физической шины: фильтрация, `/info`, `/info +2`, EN/RU, удаление буквы, выход из меню, USB UTF-8 при ошибке чтения. Сборка не записывает Flash.

25.12 на ПК также прошёл `make -s all build/cardkb2.bin test-shell test-lcd test-t02 test-image`.

StickS3: только USB и Grove к CardKB2, без Hat и второго питания. Команда `sg dialout -c 'make -s ram-cardkb2 PORT=/dev/ttyACM0'` успешно загрузила образ из режима ROM в RAM: `HEAP`, `LCD: 240x135 sent`, T02. `Grove PWR_CFG verified` (`0x17 → 0x1f`) подтверждает значение регистра, а не напряжение. Затем цель завершилась ошибкой: 5 попыток без успешного чтения `0x5F`, ещё 3 USB-запроса байтом `0x1e` вернули ошибку. Это обобщённая ошибка чтения, не обязательно NACK. Записи во Flash не было.

Владелец подтвердил, что после запуска из RAM печатал с CardKB2 на StickS3. При повторной USB-проверке на `/dev/ttyACM0` все 6 запросов `0x1e` остались без ответа. NACK не зафиксирован, причина отсутствия ответа неизвестна. Смена режима CardKB2 не подтверждена.

**T04 возобновлён.** В обычной сборке с `CARDKB2_POWER=1` загрузчик после успешной инициализации дисплея и вывода заставки пытается установить `BOOST_EN` без диагностических сообщений. При `0` или без параметра бит не меняется (питание принудительно не выключается), опрос GPIO сохраняется. `ram-cardkb2` по-прежнему запускает отдельный диагностический образ.

На ПК для новой версии прошли:

- `make -s all build/cardkb2.bin test-shell test-t02 test-lcd test-t01-host`;
- переключение `CARDKB2_POWER=0 → 1 → 0` с `test-t01-host`: после возврата к `0` RAM- и Flash-образы побайтно совпали с исходными образами для `0`;
- `make -s CARDKB2_POWER=1 STORAGE_OFFSET=0x538000 STORAGE_WRITE=1 all test-t01-host`.

**RAM-прогон `91a5815` на StickS3.** Команда `sg dialout -c 'make -s CARDKB2_POWER=1 STORAGE_OFFSET= STORAGE_WRITE=0 ram-t02 PORT=/dev/ttyACM0'` успешно загрузила образ в RAM без записи во Flash. SHA-256 `build/respect.bin`: `b8ddac786d0a3667446f67ff51d4fefd30d0e9c74aa09e48d38c0555474c62f3`. В логе: `HEAP`, `LCD: 240x135 sent`, T02 `0x11 → 0x21`. После повторного открытия USB четыре запроса `0x1e` и команда `/info` остались без ответа. Это не доказывает NACK.

**Результат проверки без перезагрузки.** После повторной загрузки того же образа `91a5815` с `CARDKB2_POWER=1` в RAM и отключения USB без сброса владелец подтвердил работу StickS3 и CardKB2 от аккумулятора и вывод `info` на LCD по запросу с клавиатуры. Холодного старта и записи во Flash не было. Соблюдать [условия подключения и питания](HARDWARE.md#ввод-с-cardkb2): только USB и Grove к CardKB2, без Hat, второго источника и внешних 5 В на Grove/EXT_5V. Не записывать Flash и не менять eFuse, Secure Boot или Flash Encryption.

Затем вручную набрать с CardKB2 `/info +2` и проверить EN/RU: набрать `echo ` в EN, нажать B, набрать `Ghbdtnz`, стереть `я`, нажать B, открыть меню A и удержанием A вернуться к строке. Enter должен вывести `Привет`. Отдельно проверить `Fn + 1` в меню и старт без клавиатуры с `/info` по USB. До этих проверок T04 остаётся открытым.

## T04 · Меню и EN/RU · 20.12.2026

`make -j2 all test-shell test-lcd test-image test-t02` прошёл, включая проверки дребезга, удержания без повторов, русской раскладки и восстановления черновика после меню. На StickS3 rev 0.2 через `sg dialout -c 'make ram-shell PORT=/dev/ttyACM0'` загружен образ SHA-256 `9d837241caa7a563961440b3cc1c05179f49edbb8f978719229c22452ae62129`. Ввод `echo ` → Ctrl+G → `ignored` → Esc → Ctrl+K → `Ghbdtnz` → Backspace → Ctrl+K → `!` → Enter дал `Привет!`. Вызов меню и возврат проверены через USB. Физические нажатия A/B требуют отдельной проверки: с черновиком `echo Привет` коротко A, коротко B, удерживать A около секунды, проверить сохранность черновика и индикатор RU, затем коротко B для EN.

Владелец проверил `c6d3c95` на StickS3 без CardKB2: при выходе из меню строка сохранилась, короткое нажатие A также вернуло терминал. Переключение через B и удержание A отдельно не подтверждены.

## T05 · Цвет терминала · 20.12.2026

Ubuntu: `make -j2 all test-shell test-lcd test-image test-t02` прошёл. В тесте дисплея проверены все 16 пар RGB565, различие текста и фона, инверсия для 0 и возврат к исходным цветам для 15. Тест команд проверил сохранение индекса 10 после неверных аргументов.

StickS3 rev 0.2, USB, `sg dialout -c 'make ram-shell PORT=/dev/ttyACM0'`, SHA-256 образа `bfe1509829c578c87b9f94447ec08300d227fd251c8cec19462c78b2b64f2495`. Получено `OK` для `color 0`, `/color 10`, `color 15`; `ERR color` для `color 99`, `color x`, `color`. После ошибки терминал отвечает. Для визуальной проверки оставлена последовательность `clear`, `color 10`, `color 99`, `echo Привет, мир!`: ожидается светло-зелёный текст на чёрном фоне.

## T05 · Цвет панелей и меню · 21.12.2026

На `cdbc4a2` владелец подтвердил зелёный текст, нижнюю полосу и меню после `color 10` и ошибки `color 99`, но заголовок оставался белым. В новой сборке все области используют одну палитру. `make -j2 all test-lcd test-shell test-image` прошёл на Ubuntu. Проверены обновление всех 135 строк, сохранение RU и палитра меню. На StickS3 rev 0.2 образ SHA-256 `7c9c44cae91b550dddea29ebcbadf4a410ea50a47fdc7c8cdbd5c6e0baa17e87` прошёл `sg dialout -c 'make ram-shell PORT=/dev/ttyACM0'`. Затем `clear`, `color 10`, `echo Привет, мир!` приняты. Визуально сверить цвет обеих полос до и после A → B → A.

Владелец проверил `48451e8` на StickS3: после `color 10` зелёный цвет сохраняется во всех областях экрана при переходах кнопками. Визуальная проверка общей палитры пройдена.

## T05 · Три страницы info · 21.12.2026

Ubuntu: `make -j2 all test-shell test-t02 test-heap test-image` прошёл. StickS3 rev 0.2, USB Serial/JTAG: `sg dialout -c 'make ram-shell PORT=/dev/ttyACM0'`, SHA-256 образа `300aef7f349cc4b0a1750b4293734e50649aae563a6830123301a9d796f11782`. Вход `0x40390018`. Результаты последовательных запросов:

| Команды | Наблюдение |
| --- | --- |
| `/info`, `info` | 40 000 000 Гц, одно активное ядро, время от входа в ядро выросло с 2 до 13 с |
| `info 2`, `/ps` | Две задачи; переключения 163 → 1133, A 3279672 → 22677732, B 363938 → 525740, по 2048 байт стека |
| `/info 3`, `/mem` | В арене 4096 байт свободно 4080 одним блоком; пик владельца 1 — 2048, остаток 0 |
| `info 4` | `ERR info: 1-3`, следующие команды приняты |

Визуально проверить размещение страниц можно через [USB-терминал](HARDWARE.md#диагностика-на-экране). T05 остаётся открыт: `reboot`, `halt` и полный прогон таблицы.

## T05 · Завершение RAM-сеанса · 21.12.2026

StickS3 rev 0.2, образ SHA-256 `5d6391bee2c230619d94f4aeac38b6d4a86836a2dac5517696696a81cf354a5e`, вход `40390018`. На ПК прошёл `make all test-image test-t02 test-heap test-lcd test-shell test-app`. Из ROM `sg dialout -c 'make ram-shell PORT=/dev/ttyACM0'` проверил по USB обе формы шести команд и отказ при аргументах у двух завершающих. Switches 163 → 2637. Визуально LCD заново не оценивался.

Отдельно, по одной команде на RAM-загрузку: `/halt` и `halt` вернули `Halted. Press hardware reset.`, без приглашения и ответа на следующий `info` за 2 с. После `/halt` вернули ROM через USB reset по CONTEXT. `reboot` вернул `Rebooting. RAM session ends.`, последующий `make ram-t02` без сброса успешен. `/reboot` дал `rst:0x3 (RTC_SW_SYS_RST),boot:0x0 (DOWNLOAD(USB/UART0))` и `waiting for download`. Постоянных записей пока нет, сохранность пакетов проверять отдельно в T09.

## Wasm3 · переносимый адаптер · 21.12.2026

`make test-vm` на ПК: отказ на обрезанном заголовке, 10 отдельных экземпляров `build/probe.wasm`, у каждого два вызова present и цвет из события. `make build/vm.o` — только промежуточный объект Xtensa call0, не аппаратный тест. Исходники [Wasm3](https://github.com/wasm3/wasm3) с лицензией загружаются в build по фиксированной ревизии из Makefile. Проверять только локальные программы.

## Внешний WASM и HYPE в RAM · 21.12.2026

StickS3 rev 0.2, USB `ttyACM0`, `make ram-lcd`, вход `403b0018`, T02 `11` → `21` (hex). SHA-256 образа `3aa344e63f052c6bd0330f6c2a6be9fb6f105f28dad774e4f22e974b3968fe38`, пакета `2263afa86a437f2d4ec2296e5d8492384107b3d7dde54eb51c5fab9d57eba376`. Первый клиент не учёл оставшееся `> `, исправлено. `make send-probe` вернул `RAM install OK`, `WASM present: 2 RGB565: 2016`. Подтверждён USB-ответ, цвет на LCD не оценивался. Проверки ПК `make all test-image test-t02 test-heap test-lcd test-shell test-app test-vm` успешны. Для увеличенного RSK1 повреждения проверяются выборочно по телу и полностью по заголовку.

`sg dialout -c 'make check-probe PORT=/dev/ttyACM0'` в работающем терминале EN: 10 запусков C-примера, успешная замена на тестовый WAT с инверсией (`2016` → `63519`, один present), семь отказов: битая сумма, усечение, версия, длина, неподдерживаемый импорт с пересчитанной суммой, ошибка обработчика и цикл. После каждого отказа предыдущая программа даёт прежний результат. В конце исходная программа восстановлена. T07/T08/T10 частично: фиксированный профиль, нет пользовательских данных, диагностики причины ловушки и прав. T09/T11 не закрыты.

## Слот калькулятора · 21.12.2026

`make all test-image test-t02 test-heap test-lcd test-shell test-app test-vm`, затем на StickS3 в RAM `make ram-shell` и `make check-probe`, USB, SHA-256 `8a74218679f3faaca4202fbc500c99518356f72357341f81af5ed5be043744bc`. Все успешны. Внешний WAT сложения: `/calc -32768 + 7` → `-32761`, выход из диапазона и неполный ввод → `ERR calc`, `/run 31` → два present и 31, `/calc 123 + 45` → `168`. Генерация в этом тесте не участвовала.

## T06 · Локальная генерация и обновление · 21.12.2026

StickS3, образ `8a742186…`, `sg dialout -c 'make demo PORT=/dev/ttyACM0'`. FastAPI отклонил неверный пример (422). Реальная локальная Qwen сгенерировала `a + b`, затем `a * b` в фиксированной обвязке. Zig внутри Docker, Wasmtime, передача HYPE по USB. Первая ревизия `c9ebce79-5faf-4203-876d-a8a507a4025f`, SHA-256 `cbdb3449b48f94be19d64065e355c35bf196edb878c24f120a55db907d595ada`: `6 + 7` → 13, умножение отклонено. Дочерняя `88a3aacb-a852-4eee-98bb-4e89baa29f8e`, `2b3d8953a50fcb0151f49d9d004a66580813d6e86434dbedb41fddd89ed45585`: `8 * 9` → 72. После остановки API через USB `22 + 41` → 63, `-13 * 17` → -221, `6 + 7` → 13. Питание не прерывали, ПК подключён для ввода. Протокол ограничен калькулятором, до T09 нужен холодный старт.

После ревью на ПК прошли:

- `python3 tests/publication.py` — 4 теста.
- `uv run --offline --no-project --with wasmtime==30.0.0 python -B -m unittest tests.builds` — 11 тестов.
- `uv run --offline --no-project --with wasmtime==30.0.0 --with ziglang==0.13.0 --with fastapi --with llama-cpp-python==0.3.38 --index https://abetlen.github.io/llama-cpp-python/whl/cpu python -B -m tests.builds_live` — реальная локальная модель, Docker Zig и временный ROOT; прямой вызов `server.api`, затем `*` с parent и snake, verify/export/check. Временные данные удалены.

Это не проверка HTTP или USB и не показ; T06 остаётся открыт. Следующая проверка — сценарий T06 во время показа с изменением запроса и сохранением артефактов.

## USB-чат и квадрат · 21.12.2026

`make -j2 all test-shell test-t02 test-heap test-image test-app test-vm test-lcd` прошёл. StickS3, RAM, образ `a6520fd15155f6e53a3c1161da3c3dc63bbaec8ce2fdc7e05088e66c6016e5cb`, вход `403b0018`. `make ram-shell` и `make demo-chat` на `/dev/ttyACM0`: русские запросы через USB, Qwen `a + b` (375 байт HYPE, `cf0a4326-8006-4b37-b632-1ff1840b1f40`) и `a * a` (408 байт, `8829fb4b-67b6-4ff7-ae1a-d5dfcc813f8c`). До согласия `/begin` отклонён. После `/no` и после отказа при несовпадающей сумме квадрат недоступен, сложение работает. После `/yes` и установки `7 ^ 2` → 49. При остановленном API `22 + 41` → 63, `-13 ^ 2` → 169. Согласие подавал тестовый клиент, визуальная оценка LCD не проводилась. [Ручная проверка](DEFENSE.md).

## Сетка и долгий сеанс WASM на ПК · 21.12.2026

`make test-vm test-app` прошёл. Из C собран внешний `build/snake.hype`. Wasm3 на ПК исполнил начальный кадр, четыре хода до еды, проверены рост, поворот влево, следующий кадр, перезапуск и закрытие. Это проверка API, без устройства.

## Внешняя змейка на StickS3 · 21.12.2026

Ubuntu `make all test-t02 test-heap test-lcd test-shell test-image`, StickS3 rev 0.2 в ROM: `sg dialout -c 'make ram-lcd PORT=/dev/ttyACM0'`, затем `sg dialout -c 'make check-snake PORT=/dev/ttyACM0'`. SHA-256 образа `0496280b637ef3746c37c201d70637b0d0fcc6d9fa0a66d0bc019224a7877a99`, HYPE 1681 байт `b39ba6d0c2c212ba64b95ed7da944d587dde26b7af42efb281f4d46c76e721ae`. В обоих циклах кадр 1 (8,7), кадр 4 (11,7), после `a` кадр 7 (11,4), после `r` кадр 8 (8,7), `q` → `Snake stopped`, `add 6 7` → 13. Подтверждены показания сетки из памяти WASM и возврат через USB. Физические кнопки и видимость LCD в игре требуют визуальной проверки.

## Совместная репетиция калькулятора и змейки · 21.12.2026

StickS3 в RAM, тот же образ `0496280b…`. `make test-vm` на ПК и `sg dialout -c 'make demo-chat PORT=/dev/ttyACM0'` успешны. Запросы прошли через USB-чат. Калькулятор `7047abd9-c790-4afd-8a26-337de244dd10`, обновление после проверки отмены и подмены `58ce5a98-df78-4e8c-b146-0a779553da9e`. Для змейки `d3b24e67-726a-420c-9d19-54f0d0d3d98a` модель вернула `START_X = 12`, Zig собрал вариант из шаблона, HYPE 1681 байт. До и после остановки API: (12,7) → (15,7) → (15,4) → (12,7), выход в терминал. В том же сеансе без сервера `22 + 41` → 63, `-13 ^ 2` → 169 и `6 + 7` → 13. USB нужен для ввода. Холодного старта не было.

## T03 · Память внешнего приложения · 21.12.2026

Ubuntu: `make -j2 all test-image test-t02 test-heap test-lcd test-shell test-app test-vm` успешно. StickS3 rev 0.2, USB, `make ram-lcd`, вход `403b0018`, SHA-256 образа `aa3d4b66923825b30af38168b38bfc54322d08b3bda6c5455615cc26b916b408`. `sg dialout -c 'make check-snake check-vmem PORT=/dev/ttyACM0'`: после двух функциональных запусков до начала измерений свободно 98 288 байт из 98 304, один блок, заголовок 16 байт. Во всех десяти циклах `/snake`, `d`, `/vmem`, `q`, `/vmem` у владельца 1 во время игры 75 200 байт, 41 блок, пик 75 200. После каждого выхода 0 байт и блоков, свободно 98 288 одним блоком, счётчик принудительно освобождённых байт не вырос с нуля. Объединение соседних блоков проверено ранее на той же плате (20.12).

`/vmem` доступна в чате и игре. Счётчики относятся к отдельной арене Wasm3, единственный пользователь — задача терминала. Пик и `Reclaimed` накопительные за текущую загрузку. Статические слоты программ, буферы вывода и стеки задач в этот замер не входят. Для повтора с уже установленной змейкой достаточно `make check-vmem`.

## Возврат приложений из локального архива · 21.12.2026

`make test-session` на ПК: 4 теста — неполный ответ, конфликт второго слота до первой записи, повтор после потери подтверждения, подтверждение без изменения слота. Сборка и остальные проверки `test-image test-t02 test-heap test-lcd test-shell test-app test-vm` прошли. На StickS3 `/reboot` вернул `RTC_SW_SYS_RST`, `DOWNLOAD(USB/UART0)`, `waiting for download`. Затем `make ram-shell PORT=/dev/ttyACM0` через dialout, образ SHA-256 `f1ee46b1ce9219bc196054c7075148fcbe32ce5f2fa7e5eb27a8563cb13e99c3`, вход `403b0018`. Слоты пусты. Без сокета FastAPI, `uv run --offline`, [команда восстановления](HYPE.md#возврат-приложений-в-ram-с-пк) вернула calc 0.1.1 (161 байт WASM, `9b8f4608`) и snake 0.1.0 (1438, `5e9c1de1`). Повтор — `already installed` для обоих. `7 ^ 2` → 49, `tests.snake.play` (12,7) → (15,7) → (15,4) → (12,7), выход, `-13 ^ 2` → 169. Проверка повторной доставки с ПК, T09 остаётся открыт.

## Возврат и обновление приложений на StickS3 · 21.12.2026

После `make ram-shell PORT=/dev/ttyACM0` повторно выполнены `make test-image test-t02 test-heap test-lcd test-shell test-app test-vm test-session` на Ubuntu: все тесты прошли. В RAM без сервера восстановлены `calc 0.1.0` и `snake 0.1.0`; инвентарь подтвердил размеры 128 и 1438 байт и хеши `9f35e86a` и `5e9c1de1`. Обновление калькулятора через `/offer` с внутренним хешем HYPE, `/yes` и передачу пакета установило `calc 0.1.1`, 161 байт, `9b8f4608`.

На той же RAM-сборке по USB получено: `/calc 6 + 7` → `13`, `/calc 7 ^ 2` → `49`, `/calc -13 ^ 2` → `169`; `/snake` → `Frame 1`, координата `(12,7)`, `a` → `OK`, `r` → `OK`, `q` → `Snake stopped`. После выхода `/vmem` показала `Live: 0`, `Blocks: 0`, `Free: 98288`, `Largest: 98288`. Это проверка установки, обновления и локального запуска в RAM; Flash, холодный старт и автономность без USB ещё не подтверждены.

## T01 · Восстановление исходной Flash · 21.12.2026

Проверена резервная копия `~/RespectOS-backups/StickS3-UiFlow2-20261220.bin`: размер 8 388 608 байт, `sha256sum -c` вернул `OK`. Плата совпала с записью: ESP32-S3-PICO-1 v0.2, MAC `1c:e4:cb:63:a1:6c`, Flash 8 MB. До записи прочитано состояние защиты: flags `0x00000000`, `Secure Boot: Disabled`, `Flash Encryption: Disabled`. По разрешению владельца выполнена команда `write_flash --flash_mode keep --flash_freq keep --flash_size keep 0x0` без отдельного стирания. Записано 8 388 608 байт, esptool сообщил `Hash of data verified`; отдельный `verify_flash 0x0` вернул `verify OK (digest matched)`. После короткого нажатия питания владелец увидел UiFlow2 на LCD, USB сменился с ROM `303a:1001` на `303a:832b` (`StickS3(UiFlow2)`). Состояние eFuse-защит повторно не изменилось.

## Host-проверка журнала постоянных пакетов · 21.12.2026

`make test-store` прошёл на Ubuntu. Проверены пустой том, запись двух версий одного слота и выбор последней, восстановление после повторного mount, обнаружение повреждения данных через CRC32. Полная сборка и наборы `test-image test-t02 test-heap test-store test-lcd test-shell test-app test-vm test-session` прошли. Проверка использовала массив RAM, не физическую Flash. Для аппаратного этапа ещё нужны таблица разделов RespectOS и драйвер чтения/записи NOR Flash; восстановленная Flash UiFlow2 не изменялась.

## HAL Flash и карта RespectOS · 21.12.2026

Добавлены `filesystem/flash.[ch]` с проверкой границ раздела и выравнивания erase, а также `filesystem/layout.h`: boot-область `0x000000..0x100000`, storage `0x100000..0x800000`, сектор 4096 байт. `make check-layout` подтвердил, что текущий RAM-образ `build/respect.bin` размером 86976 байт помещается в boot-область; `esptool image_info` подтвердил checksum и hash. HAL проверен RAM-моделью, запись физической Flash не выполнялась.

## T01-host · Кандидат на холодную загрузку

На ПК прошла команда `make test-t01-host test-store check-layout` (esptool 4.9.0). `build/respect-flash.bin`: 86 976 байт, SHA-256 `f1ee46b1ce9219bc196054c7075148fcbe32ce5f2fa7e5eb27a8563cb13e99c3`. Смещение во Flash `0x0`, входы собственной второй стадии и ядра — `0x40378120` и `0x403b0018`. Проверка отклонила усечённый контейнер, неверный хеш, выход за boot-область и неверные адреса входа, в том числе неверный вход ядра при пересчитанных контрольных суммах. К плате не обращались; T01 остаётся открытым.

## T01 · Запись кандидата на StickS3

Перед записью ROM подтвердил ESP32-S3-PICO-1 v0.2, Flash 8 МиБ, Secure Boot и Flash Encryption отключены. Полный снимок до записи сохранён вне Git и сверен командой `verify_flash`. С разрешения владельца esptool 4.9.0 записал проверенный выше `build/respect-flash.bin` по смещению `0x0`; стёрты секторы `0x000000–0x015fff`. Повторный `verify_flash` для 86 976 записанных байт вернул `verify OK (digest matched)`. Настройки защиты не изменялись.

После полного отключения питания и повторного включения StickS3 USB-журнал показал `boot:0x8 (SPI_FAST_FLASH_BOOT)`, `mode:DIO`, вход ROM `0x40378120`, `RespectOS: stage2 v1`, диапазон ядра `403b0000-403c45a0 entry=403b0018`, `RespectOS: kernel entered` и строку `HEAP`. Оба адреса входа совпали с `_start` в `build/boot.elf.map` и `build/kernel.elf.map`. Использована собственная вторая стадия RespectOS. После строки `HEAP` USB-устройство отключилось от монитора; причина не установлена. T01 подтверждён.

## T09 · Обрыв обновления и границы Flash на ПК · 21.12.2026

До исправления `make test-store` воспроизвёл запись поверх незавершённого хвоста. После исправления тест прошёл: при обрыве данных или неполном magic доступны старые CALC и SNAKE, при полном — новый CALC. Запись поверх грязного хвоста отклоняется без изменений. Нулевой magic и повреждение CRC отклоняются. `tests/flash_bounds.c` проверяет адреса вызовов HAL, границы STORE, защиту загрузочной области от записи и стирания, переполнения и выравнивание секторов.

`cc -I. -fsanitize=address,undefined -g filesystem/store.c filesystem/flash.c tests/store.c -o build/store-san && build/store-san` прошёл без диагностик. `make test-t01-host` — 6 тестов прошли. Журнал в массиве и HAL с тестовыми обработчиками проверены отдельно, не на физической Flash. Автономность T09 пока не подтверждена.

## Исполнители · 22.12.2026

15:03–15:06 UTC+6, `python3 tools/kaminet.py --background --bench`: 25 исходных ID, после повторного каталога 27, проверено объединение из 29 без пропусков. Один запрос `Reply with exactly OK`, не потоковый, до 128 токенов, 30 с ожидания чтения, до трёх одновременно. 18 HTTP 503, 2 HTTP 403, 6 тайм-аутов, nemotron-3.5-lightning исчерпал лимит. nemotron-3.5-super-vl (6,278 с) и gemini-3.5-flash-lite (6,583 с) ответили OK, оба получили 503 на первом шаге проверки инструмента. Полные времена и счётчики — локальный `build/kaminet-bench-1797930188.json`. Рейтинг и маршруты не менялись. Повторять после восстановления API.

Linux, `PYTHONPATH=tools python3 -m tests.watch`: при порогах 0,4/0,5/0,9 с быстрый сосед завершился за 0,12 с, тишина за 0,42 с, повтор одного события за 0,54 с, поток разных событий за 0,92 с. Потомок, игнорирующий TERM, убран за 0,71 с (PID отсутствует в /proc); после частичной записи сработала замена a → b без потери файла. Это имитация, не проверка качества правок модели.

`python3 tools/kaminet.py [--complex] 'задача' ...` — до трёх **только хостовых** заданий с разными файлами, указывать пути в тексте. 30 с до текста/готового инструмента, 90 с без прогресса, 180/300 с всего на попытку. Не передавать операции с устройством. Перед интеграцией проверить diff и новые файлы. `--refresh` обновляет рейтинг; из 59 записей каталога в последнем прогоне короткую пробу прошла gpt-6-astra.

Обновление 22.12: для `--complex` снят общий предел 300 с, остаются 30/90 с и 180 с для обычных работ. `PYTHONPATH=tools python3 -m tests.watch` прошёл, включая повтор step_finish (15 выходных токенов, не 30) и сумму двух тестовых ответов (10+12). `python3 tools/kaminet.py --catalog [модель ...]` — отдельный свежий каталог и до трёх проб без смены маршрутов, `build/kaminet-catalog.json`. `end_to_end_tps` включает ожидание сервера, не скорость декодирования; отсутствие usage не равно нулю. `build/kaminet.json` хранит статистику завершённых шагов последних 100 попыток.

Второе обновление: `--complex` теперь 90 с до первого события и 90 с простоя, без общего предела. `--background` возвращает PID диспетчера и закрытый журнал `build/agents-*.log`. `--selected` берёт прошедшие пробы из последнего `--catalog` не старше 30 минут. Запускать одну группу CLI за раз. При сбое CLI для отдельных коротких правок `python3 tools/kaminet.py --background --draft путь начало конец 'задача'` передаёт модели только выбранные строки отслеживаемого файла и сохраняет предложение в `build/draft-*.diff` без применения. Перед отправкой проверить отсутствие секретов. Три фоновых задания проверены параллельно с испытаниями на ПК. По API в каталоге из 44 записей MiMo и GPT-6.1 Sol прошли два шага (72 и 29 выходных токенов), но CLI нестабилен. `PYTHONPATH=tools python3 -m tests.watch` прошёл.

## T09 · Проверка владельцем и заголовок Snake · 23.12.2026

На `ca75380` владелец подтвердил работу после инструкции по проверке от аккумулятора. Дефект: верхняя белая строка RespectOS исчезает при проходе змейки через верхнюю границу. Прежняя сетка занимала строки 0–127, пересекала заголовок 0–14 и отдельно чистила 128–134. Пакеты и контракт 30×16 менять не требуется: в Snake строки 0–14 игровые, последняя — шкала.

Kaminet `/models`: в первом срезе 76 ID, из них 9 Nemotron. `nvidia-nemotron-3.5-super` прошёл вызов инструмента и выражение C за 9,49 с, `nemotron-3-ultra-550b-a55b` за 13,18 с. `nvidia-nemotron-3.5-lightning` остановился на проверке выражения (9,90 с). Реальная правка консоли и самоидентификация Ultra совпали с ID маршрута; на двух других задачах Super и затем Ultra остановлены по отсутствию прогресса. Не считать короткую пробу гарантией успешной разработки.

`75546a6`: `make -s all test-lcd test-shell test-storage test-vm` и `make -s STORAGE_OFFSET=0x538000 all test-t01-host` прошли. В `test-lcd` добавлен захват всех полос: первый кадр строго 15–134, переход 14 → 0 не пишет в заголовок или шкалу, неизменённый кадр не пишет ничего. На исходной плате сначала `ram-shell`, затем из Flash `/apps`, 13, 49, `/snake`, `r` и `d` с опросом `?` до 14 → 0, `r` и `a` до 0 → 14, `q`, `/vmem` Live: 0. Визуальный результат нового образа ещё не подтверждён владельцем.

Проверены ROM, MAC, XMC 8 МиБ, UiFlow2 и полный снимок `~/RespectOS-backups/StickS3-before-grid-20261223-143048.bin` SHA-256 `56d5dbb2f38c55e080bdba6e90e2ef42ec5d87b7fcb143f5cba3d1743b52cabc`, verify OK. Образ 91776 байт, SHA-256 `03c1052931f2cac629539c71fa734e8a538e661c106c5ea7462724bfcc8bb390`, стирание `[0,0x17000)`. verify_flash OK для образа и неизменённых банков по 0x538000. До и после flags 0, Secure Boot и Flash Encryption Disabled. Старт из Flash 20 МГц, CRC 1666147526, оба restored.

CLI Nemotron Super VL не завершили две задачи в отведённое время. Lightning остановлен при выходе за назначенные файлы. Рендерер и тест закончены резервным DeepSeek через CLI. Конфигурация трёх агентов оставлена на NVIDIA, модель архитектора не менялась.

## T09 · Старт из Flash с Super WDT · 23.12.2026

Исходный StickS3, ESP32-S3-PICO-1 v0.2. Для обоих кандидатов: `make -s all test-storage test-shell test-vm`, `make -s STORAGE_OFFSET=0x538000 all test-t01-host`, `sg dialout -c 'UV_OFFLINE=1 make -s STORAGE_OFFSET=0x538000 ram-shell PORT=/dev/ttyACM0'` прошли. В RAM 40 МГц, обе программы восстановлены, 13, 49, Snake и Live: 0. Перед каждым обновлением проверены MAC, XMC 8 МиБ, ROM, состояние защиты и полная копия в `~/RespectOS-backups/` через SHA-256 и `verify_flash`. Сравнение снимков: выше либо начиная с 0x17000 всё неизменно. Каждый раз запись только с нуля, стирание `[0,0x17000)`, проверены образ и нетронутые банки 0x538000 (32768 байт). После обеих записей flags 0, Secure Boot и Flash Encryption Disabled.

1. `StickS3-before-takeover-20261223-140031.bin` SHA-256 `16be6e0996e6b5155e12d029f4ac93d937432c931dda6fc1187662ec1eaecc49`. Образ `813218d`, 91696 байт, `be3576e9409af0029e89cdeb1cf8b2d890e70ef685735a6a0b206a0df83adc0e`. После копирования проверенного ядра TG0 переводится из режима Flash Boot в обычный WDT со сбросом системы. Только после проверки TG0 завершается режим Flash Boot RTC. Из Flash прошли LCD, обе строки restored и T02, но повторялся сброс с PRO `0x12` (Super WDT). Не путать с первоначальным TG0 `0x07`.
2. `StickS3-before-SWD-20261223-140702.bin` SHA-256 `c9cf4358bc4be9c4c6e0c3cbcb422e58260b61af62feb94020dfb5f043e04c16`. Образ `ca75380`, 91760 байт, `e20278be599a13d07f019aedcec16bcac6c3638d24304238e6c979f3e886bf44`. Stage2 `0x40378188`, ядро `0x403b0018`. Автоподача Super WDT по [ESP-IDF v5.3](https://github.com/espressif/esp-idf/blob/v5.3/components/bootloader_support/src/esp32s3/bootloader_esp32s3.c), TG0 активен. После однократного `--after watchdog_reset` из ROM без RAM-загрузки: PRO 1, TG0 `0004c000` → `e0048000`, RTC `00013214` → `00012214`, CPU 20 МГц, LCD, CRC32 1666147526, оба restored, T02 и приглашение. USB сменился на ttyACM1. Это не холодный старт от батареи.

Проверять без установки: определить порт через `python3 -m serial.tools.list_ports -v 303a`, открыть 115200 с тайм-аутом 8 с, `tools.send.request(port, '/apps', None)` (первый ответ после захвата был `ERR input`, далее дважды версии CALC 0.1.1 и SNAKE 0.1.0), `/calc 6 + 7` → 13, `/calc 7 ^ 2` → 49, `tests.snake.play(port,12)` дважды: (12,7) → (13,7) → (13,5) → (12,7), `/vmem` Live: 0, Largest: 98288. За 10 с ПК uptime вырос с 30 до 40 с. Не запускать `tests.snake` как программу: она устанавливает пакет. Остались две репетиции от батареи и визуальная проверка. Нет записи из ядра.

После простоя без открытого терминала: `/apps` и 13, 49 повторены, uptime 113 с, 5665 переключений, Live: 0. Плата оставлена в терминале из Flash. Короткая проба Kaminet `deepseek-v4.1-flash` вернула 403; исполнители работали через CLI `opencode/deepseek-v4.1-flash-free`.

## T09 · Подача TG0 · 23.12.2026

`5dbae1d`. Сверены адреса, ключ и последовательность записи с ESP-IDF v5.3 (esp32s3: reg_base.h, timer_group_reg.h, mwdt_ll.h). Подача не меняет режим или длительность WDT. В `halt` задачи остановлены, но процессор занят опросом CCOUNT. Проверка `/halt` зависла на стороне ПК, результат не засчитан.

- ПК: `make -s all test-storage test-shell test-vm`, `make -s -f tests/storage_vm.mk test-storage-vm`, `python3 tools/t09_sectors.py`, `make -s STORAGE_OFFSET=0x538000 all test-t01-host` успешно. Карты: stage2 `0x4037812c`, ядро `0x403b0018`, конец `0x403c551c`.
- Исходный StickS3, `sg dialout -c 'UV_OFFLINE=1 make -s STORAGE_OFFSET=0x538000 ram-shell PORT=/dev/ttyACM0'`: LCD, SPI CRC32 1666147526, оба restored, 40 МГц. `/apps`, `/calc 6 + 7` → 13, `/calc 7 ^ 2` → 49, `tests.snake.play(port,12)` → (12,7), (15,7), (15,4), (12,7), `/vmem` Live: 0, uptime 41 с. Без установки.
- Перед записью сверены UiFlow2, ROM, MAC, XMC 8 МиБ, flags 0. Новый полный снимок `~/RespectOS-backups/StickS3-before-TG0-20261223-134905.bin`, SHA-256 `bcbf73d9ac972c53e253d00f7e11d7de568e36170162927da59ee98df22724c7`, `verify_flash` OK. Сверены старый образ, FF до 0x17000 и банки. Заменён только загрузочный образ (91088 байт, `bc8affba7c6ea497d5e0ab02bc9cfc0fe75c86806759bbb83e0889b9fb49e0b3`, стирание `[0,0x17000)`). Образ и нетронутые банки 0x538000 прошли verify_flash. После записи flags 0, Secure Boot и Flash Encryption Disabled.
- Старт после `--after watchdog_reset` без RAM-загрузки: новое ядро до HEAP, затем USB исчезает. При пассивном наблюдении повторные появления через ~2,75 с. Новая строка rst/Saved PC не получена: **причина сброса не установлена**. Возврат в ROM через `--before usb_reset --after no_reset --no-stub read_mac`. Не повторять сбросы в цикле. T09 открыт.

### Поправка частоты LCD · только RAM

`a5a2e51` — измерение частоты общее для загрузчика и ядра. При 40 МГц три задержки 20+120+120 мс раньше занимали минимум 1560 мс, теперь расчётно 260 мс. Повторены обе сборки и тесты `all test-storage test-shell test-vm`, `STORAGE_OFFSET=0x538000 all test-t01-host`, `ram-shell`. 91232 байта, SHA-256 `70e0a102900d3dc2fcd4dc3a8e2cdb8f0f598f06e15cde6e709e8871d19c84b2`, stage2 `0x40378144`, ядро `0x403b0018`. Первый info на 1 с вместо 3 с. CRC, обе версии, 13, 49, Snake и Live: 0 повторены, uptime 43 с. Оставлена RAM-сессия. `build/respect-flash.bin` теперь отличается от прошитого. Не считать ускорение подтверждением исправления старта из Flash.

## T09 · Физические банки и сброс TG0 при загрузке из Flash · 22.12.2026

Продолжение проверки двух процессов ниже. Только исходный ESP32-S3-PICO-1 v0.2, USB 303a:1001, MAC совпал, Flash XMC 8 МиБ. Сверены исходная UiFlow2 и два полных снимка `StickS3-before-T09-20261222-094719.bin` и `StickS3-before-T09-20261222-102431.bin` в `~/RespectOS-backups/`. Снимки совпали, отдельные SHA-256 и `verify_flash` прошли. Состояние защиты читалось в ROM, флаги 0, Secure Boot и Flash Encryption Disabled, после записи повторно без изменений.

1. RAM-кандидат с точными фазами READ 03 и CRC32. `make -s STORAGE_OFFSET=0x100000 all`, затем через dialout `UV_OFFLINE=1 make -s STORAGE_OFFSET=0x100000 ram-lcd PORT=/dev/ttyACM0`: CRC32 343951545, совпадает с `zlib.crc32` 32768 байт снимка. Повтор с `0x538000`: CRC32 457435837, все FF. Это хвост старого factory, заголовок которого уже заменён T01; `sys` начинается с `0x541000`. Окно не затрагивает sys/vfs. Не путать с `0x7f8000`.
2. `make -s -f tests/storage_vm.mk test-storage-vm`, `make -s STORAGE_OFFSET=0x538000 all test-t01-host test-storage test-shell`, `python3 tools/t09_sectors.py`, `build/test-storage-vm open build/storage-vm-banks.bin` прошли. esptool 4.9.0 записал только `build/t09-calc.bin` по `0x538000` и `build/t09-snake.bin` по `0x53c000`, по 4096 байт. `verify_flash` всего окна 32768 байт совпал с `build/storage-vm-banks.bin` SHA-256 `6f88df0570cc1647ff4fdb32a3404ce2408525571823a911a3a5a657e0cadf24`.
3. Из ROM повторный `ram-lcd` с `STORAGE_OFFSET=0x538000`: `SPI CRC32: 1666147526`, обе строки `Storage ...: restored`. По USB `/apps`: probe пуст, calc 0.1.1 161 байт `9b8f4608…`, snake 0.1.0 1438 байт `5e9c1de1…`. `/calc 6 + 7` → 13, `/calc 7 ^ 2` → 49. `tests.snake.play(port,12)` → (12,7), (15,7), (15,4), (12,7), выход. `/vmem`: Live 0, Blocks 0, Peak 75200, Free и Largest 98288. Пакеты по USB в этот сеанс не передавались. Установка в ядре во Flash не реализована.
4. До записи загрузчика снят и проверен `StickS3-T09-banks-20261222-104459.bin`, SHA-256 и `verify_flash` OK. Сравнение всех 8 МиБ: отличались лишь банки. Затем `build/respect-flash.bin` (90768 байт, SHA-256 `5377cc54c5aef4e326532371e591e960d3d1c40d2e35fc43f9268fadc576d6b4`) записан с 0, диапазон стирания `[0,0x17000)`. Загрузчик и 32 КиБ банков повторно `verify OK (digest matched)`. **Ни один перечисленный снимок не содержит новый загрузчик вместе с банками**; при следующей записи сначала получить новый полный снимок.
5. После watchdog reset повторялся `TG0WDT_SYS_RST` после `HEAP`. `Saved PC:0x4037846c` в `build/boot.elf` соответствует `delay_us` драйвера LCD. Плата возвращена в ROM через `read_mac`. В этом прогоне T09 не принят.

## T09 · Два процесса с настоящим Wasm3 и проверка платы · 22.12.2026

После перехода на штатный runtime/profile.S в GDB достигнуты vm_play и vm_step, но не vm_close. Пересборка объектов m3 с `-Os` как в `test-vm` вместо сборки без оптимизации устранила отказ первого шага. Причина зависимости от оптимизации глубже не установлена. `make -s test-storage test-shell test-vm`, `make -s -f tests/storage_vm.mk test-storage-vm` и отдельно `build/test-storage-vm open build/storage-vm-banks.bin` прошли. Проверены пустые слоты в новом процессе, восстановление из 32768 байт без пакетов на входе, 6+7, 19+4, Snake от X=12, движение, поворот, сброс и выход. SHA-256 образа `ec467dc120d97516f960c513126a6c24fc6a7640216dc47e96c6a76e8dda651b`.

На исходном USB 303a:1001, MAC сверён, ROM v0.2, XMC 8 МиБ, flags 0, обе защиты Disabled. Исходная UiFlow2 SHA-256 OK. В `~/RespectOS-backups/` снимок `StickS3-before-T09-20261222-094719.bin` (8388608 байт), отдельная SHA-256 `e896d81b…`, `verify_flash` digest matched. Выше 1 МиБ совпадает с UiFlow2. Последние 32 КиБ FF, но старый VFS `[0x641000,0x7ff000)` занимает 28 КиБ этого окна. Не считать пустые сектора разрешёнными для перезаписи.

Промежуточный кандидат `make -s STORAGE_OFFSET=0x100000 all test-t01-host` прошёл. Первая RAM-передача прервана лимитом оболочки 25 с; после возврата в ROM `sg dialout -c 'UV_OFFLINE=1 make -s STORAGE_OFFSET=0x100000 ram-shell PORT=/dev/ttyACM0'` прошла с лимитом 85 с. Вход 403b0018, HEAP, LCD, T02, стеки 2048/16384, обе строки Storage unavailable. Это не доказательство корректности SPI1: эталон CRC32 для 32768 байт с 0x100000 — 0x148048b9. Записи Flash не было.

Повтор с квадратом: старый пакет `7047abd9…` ревизии 0.1.0 ожидаемо не прошёл проверку `7 ^ 2`. Для `tests/storage_vm.mk` выбран ранее созданный `bed8871a…` (0.1.1, digest `9b8f4608`). С ним обе стадии и отдельное повторное `open` прошли, включая 49; новый SHA-256 банков `6f88df0570cc1647ff4fdb32a3404ce2408525571823a911a3a5a657e0cadf24`. `make -s all test-shell test-storage` и `make -s STORAGE_OFFSET=0x100000 all test-t01-host` прошли. В варианте с хранилищем короткое A открывает меню, затем A вычисляет 6+7 и 7^2, B запускает игру. В игре A/B — поворот, удержание A — выход. Это привязки в исходниках, физически с пакетами ещё не проверены.

## T09 · Два банка на слот и восстановление HYPE · 21.12.2026

На ПК `make -s test-storage all test-t01-host` прошла. Эмулятор NOR проверяет обрыв записи, ошибки чтения и независимость CALC и SNAKE. `tests/package_storage.c` проверяет подтверждение, сохранение и восстановление CALC, неверную сумму и отказ записи с настоящим SHA-256, но заменителем VM. В обычной сборке Xtensa хранилище отключено; на плате не проверяли. После обрыва самой первой записи без валидного банка автоматическое форматирование не выполняется.

## T09 · Кандидат с чтением SPI1 и настоящий Wasm3 · 22.12.2026

На ПК `make -s STORAGE_OFFSET=0x7f8000 all test-t01-host` прошла после устранения ошибки `objcopy: 'FORCE': No such file`. 3 + 3 теста. `build/respect-flash.bin`: 90 480 байт, SHA-256 `7ce1fba03d0dc1cd66d1177d494abc6335378fcc0fb5778ff3a8fc25182d1b00`, boot `0x40378120`, kernel `0x403b0018`. Адрес `0x7f8000` — параметр пробной сборки, не подтверждение свободного места на плате.

На том же ПК `make -s -f tests/storage_vm.mk test-storage-vm` прервалась: `package install rejected: game-offer (1681 bytes)`. Образ банков этого прогона не использовать для прошивки.

## T09 · Host-проверка Wasm3 и восстановления из NOR · 23.12.2026

После пересборки `make -s -f tests/storage_vm.mk test-storage-vm` прошли обе фазы:

```text
storage-vm: real Wasm3 install, calculator, Snake and NOR image save passed
storage-vm: fresh-process NOR restore, calculator and Snake passed
```

Тест собрал актуальные HYPE из локального архива, установил калькулятор и змейку через настоящий Wasm3, сохранил 32 КиБ банков в модель NOR, затем открыл новый процесс и восстановил оба приложения. Проверены расчёты, переходы сетки, поворот, возврат змейки и закрытие VM. Это проверка на ПК с моделью NOR; запись из ядра в физическую Flash и холодная автономная репетиция на StickS3 остаются отдельными этапами.

## Визуальная проверка Snake · 23.12.2026

Владелец подтвердил, что Snake работает при визуальной проверке на LCD. Проверка завершена; прошивку и приложения повторно не устанавливать. Следующий этап — финальные репетиции по [сценарию защиты](DEFENSE.md).

## Сводка текущей сессии · 24.12.2026

### Подтверждённые результаты

- Владелец подтвердил минимальный сценарий.
- StickS3 запускается из Flash; CALC и SNAKE восстанавливаются из банков.
- Физическая запись CALC ядром через SPI1 в область `0x538000` подтверждена.
- На ПК rollback проверен с настоящим Wasm3.
- На StickS3 `/rollback calc` вернул `OK`, активным стал CALC 0.1.0. Команда `/calc 7 ^ 2` ожидаемо вернула `ERR calc`, поскольку оператора `^` нет в старой версии. SNAKE не изменён.
- Повторная установка CALC 0.1.1 дала `/calc 7 ^ 2` → `49`; после перезапуска CALC 0.1.1 восстановился.
- После отключения ПК и двух перезапусков владелец проверил Snake: приложение работает. Это короткая проверка, не полная репетиция.

Перед последним rollback выполнены идентификация Flash и чтение состояния защиты, сделан и верифицирован свежий полный снимок. Защита оставалась read-only: eFuse, Secure Boot и Flash Encryption не изменялись. Хеш снимка не приводится.

### Изменения кода

- Запись SPI1 включается только opt-in-флагом `STORAGE_WRITE=1`; без него драйвер остаётся read-only.
- Добавлен пакетный адаптер хранилища ядра.
- Банки получили загрузку предыдущей версии и rollback без стирания.
- Runtime разделяет проверку/пробный запуск кандидата и его публикацию; добавлен rollback CALC/SNAKE.
- Оболочка передаёт `/rollback calc|snake`.
- Расширены тесты банков, пакетного хранилища, настоящего Wasm3, терминала и SPI1.

### Проверки

Все перечисленные команды прошли; 24.12 выполнен успешный host-only повтор:

```sh
make -s test-storage test-shell test-vm
make -s -f tests/storage_vm.mk test-storage-vm
make -s STORAGE_OFFSET=0x538000 STORAGE_WRITE=1 all test-t01-host
git diff --check
```

`test-storage-vm` использовал настоящий Wasm3. Получен образ размером 93984 байта, SHA-256 `e8c51a4…`. Guard в Makefile теперь отклоняет любой offset при `STORAGE_WRITE=1`, кроме канонического `0x538000`; положительный случай с `0x538000` и отрицательные случаи с другими offset проверены. Предупреждения Wasm3 о неиспользуемых аргументах и `.note.GNU-stack` несущественны для результата.

### Ограничения

Повторная проверка 24.12 была host-only: физическая Flash и acceptance physical не изменились и не проверялись. `demo-chat` успешно запускался один раз на актуальном `PORT` и прошёл генерацию, установку, отказ, повтор и игру. Наблюдавшиеся ошибки были вызваны устаревшими port/API socket и не являются функциональной ошибкой сценария. Повторяемость полного оптимального сценария одним прогоном ещё нужно подтвердить. Физический `/rollback snake` не проверялся.

### Дополнение rollback · 24.12.2026

В `filesystem/banks` путь rollback дополнен readback/recovery. После успешного `/rollback` терминал выводит `OK`, затем `ACTIVE <slot> <version>`. Host-тест терминала ожидает `ACTIVE calc 0.1.1` и `ACTIVE snake 0.1.0` для соответствующих фикстур. В рабочем дереве также изменены `tests/banks.c` и `tests/terminal.c`.

После последней правки выполнен свежий host-only прогон:

```sh
make -s test-storage test-shell test-vm
make -s -f tests/storage_vm.mk test-storage-vm
make -s STORAGE_OFFSET=0x538000 STORAGE_WRITE=1 all test-t01-host
```

Все команды прошли. `test-storage-vm` с настоящим Wasm3 вывел:

```text
storage-vm: real Wasm3 distinct install and rollback passed
storage-vm: fresh-process rollback restore and slot isolation passed
```

Получен образ размером 94256 байт, SHA-256 `9945a8c17e3ec3443369d6fa283be38625debef23ee0cc540235c2d9b01a6eb3`, boot `0x40378188`, kernel `0x403b0018`. Проверка whitespace выбранных Markdown-файлов прошла; полный `git diff --check` для всего рабочего дерева в этой документационной сессии не выполнялся. Предупреждения Wasm3 о неиспользуемых аргументах несущественны для результата.

Ограничения сохраняются:

- физический `/rollback snake` не проверен;
- новый вывод `ACTIVE` на плате отдельно не зафиксирован;
- readback/recovery rollback на физической Flash отдельно не принят;
- полный оптимальный сценарий одним прогоном не подтверждён;
- новая запись Flash не выполнялась.

## Чек-лист

- [x] **T01 · Загрузка.** Холодный старт из Flash, входы ROM и ядра сверены с картами линковки; использована собственная вторая стадия RespectOS.
- [x] **T02 · Вытеснение.** Запустить две задачи одинакового приоритета. Первая выполняет цикл без вызовов ОС. В двух замерах растут оба счётчика, есть события переключения по таймеру.
- [x] **T03 · Память.** Проверены объединение блоков и десять циклов внешнего приложения в однопользовательской арене Wasm3.
- [ ] **T04 · Ввод.** В чистом состоянии открыт только терминал. Ввести `/info` и русскую фразу, стереть последнюю букву, сменить раскладку, вернуться кнопкой. Проверить работу при отсутствии CardKB2.
- [x] **T05 · Команды в RAM.** Пройти таблицу ниже в обоих вариантах написания. После отрицательных тестов приглашение остаётся доступным.
- [ ] **T06 · Генерация.** Изменить условие запроса во время показа. Сохранить его ID, C-исходник, версию SDK, журнал компиляции и хеш полученного пакета.
- [ ] **T07 · Установка.** Установить калькулятор без прошивки. Отклонить файл с изменённым байтом, усечённый файл, неизвестную версию, завышенную длину и запрещённый импорт. Старая программа запускается.
- [ ] **T08 · Обновление.** Сохранить данные, добавить функцию, проверить новую команду. Затем испытать пакет с контролируемой ошибкой пробного запуска. Версия, права и данные восстановлены. Проверить отказ в новом праве.
- [ ] **T09 · Автономность.** Отключить ПК, выполнить холодный старт от аккумулятора, открыть локальный терминал и обе установленные программы. Проверить вычисления и ввод в игре.
- [ ] **T10 · Ограничения.** Отозвать право и повторить вызов. Для WASM проверить обработку превышения квоты и зависшего тестового обработчика. После остановки терминал принимает ввод. Нативный эксперимент не засчитывать как тест изоляции WASM.
- [ ] **T11 · Обмен.** Отклонить несопряжённое подключение. Повторить один запрос с тем же ID, оборвать загрузку и восстановить связь. Одна установка, одна активная версия, прежние данные целы. Зафиксировать реальный транспорт.
- [ ] **T12 · Хранилище.** Сохранить заметку с кириллицей, перезапустить устройство и прочитать её. Смоделировать нехватку места на тестовой квоте. Отклонить предложение выгрузки и убедиться, что ничего не удалено.
- [ ] **T13 · Восстановление.** На тестовой сборке проверить контролируемый вход в Kernel Panic и безопасный старт при повторении. Протоколировать диагностику без секретов.
- [ ] **T14 · ИК, дополнительно.** Выбрать совместимое устройство. Сначала запретить `infrared` и убедиться в отсутствии команды. Затем разрешить и проверить одно наблюдаемое действие. Повторить без ПК.

## Учебные команды

| Ввод | Ожидается |
| --- | --- |
| `help` и `/help` | Список поддерживаемых команд |
| `echo RespectOS` | Печать `RespectOS` |
| `clear` | Чистый экран с приглашением |
| `info` | Версия, ресурсы и настоящие показатели работающей сборки |
| `color 0`, `color 10`, `color 15` | Допустимые границы, текст остаётся видимым |
| `color 99`, `color x`, `color` | Ошибка без смены прежнего цвета |
| `add 6 7`, `/add 0 0` | `13` и `0` |
| `add 6`, `add 6 z`, `add 1 2 3`, слишком длинное число | Ошибка аргументов или диапазона |
| `reboot` | Повторный запуск, сохранённые пакеты на месте |
| `halt` | Остановка обычного исполнения. Проверять последней, затем сброс. |

## Приложения для проверки

Это запросы для генерации и признаки успеха. Бинарные пакеты в комплект документации не входят.

| Пакет | Пример запроса | Проверка на плате |
| --- | --- | --- |
| `Calculator.hype` | Создай калькулятор на четыре действия с управлением с клавиатуры. | `6 + 7 = 13`. Деление на ноль обрабатывается. После обновления `7² = 49`. |
| `Snake.hype` | Сделай змейку с управлением WASD и счётчиком очков. | Меняется направление, еда увеличивает длину, кнопка возвращает терминал. |
| `Stopwatch.hype` | Выведи секундомер с паузой, продолжением и сбросом. | Время на паузе не растёт, после сброса равно нулю. |
| `Notes.hype` | Сохрани одну редактируемую заметку в личной папке. | Текст после перезапуска совпадает с исходным, доступ к чужим папкам закрыт. |
| `Plot.hype` | Нарисуй оси и график синуса от −π до π. | Кривая проходит через ноль в центре. У −π/2 минимум, у π/2 максимум. |
| `Remote.hype` | Создай пульт с одной кнопкой для доступного ИК-профиля. | Изменение на отдельном приёмнике, а не только на экране StickS3. |

## Запись одного прогона

| Поле | Результат |
| --- | --- |
| Дата, проверяющий, номер теста | — |
| Ревизия платы, версия прошивки и коммит | — |
| Версия SDK, интерпретатор или нативный режим | — |
| Транспорт и источник пакета | — |
| Действия и фактическое наблюдение | — |
| Ссылка на лог, фото или запись | — |
| Итог и ограничения | Не проверено |
