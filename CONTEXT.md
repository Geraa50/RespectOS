# RespectOS · продолжение работы, 28.12.2026

[Studio](docs/STUDIO.md) · [Сценарий S01](docs/STUDIO-S01.md) · [Приоритеты](docs/ROADMAP.md) · [Решения](docs/DECISIONS.md)

## Актуально · S04 · 28.12.2026

Полная [инструкция сдачи](docs/DEFENSE-QUICKSTART.md): подготовка с нуля, офлайн-проверка архива и восстановление DICE, отдельный запуск Studio с моделью или без неё. При живом RAM-сеансе сразу [к показу](docs/DEFENSE-QUICKSTART.md#show), без сброса.

На исходном StickS3 загружено RAM-ядро `92c7a45c…` без хранилища, реальный `dice` установлен и запущен через новый маршрут FastAPI (TestClient + физический USB). Владелец подтвердил LCD, кнопки A/B, смену числа, фона и счётчика. Порт освобождён. [Инструкция для сдачи](docs/DEFENSE-QUICKSTART.md) · [Журнал S04](docs/TESTS.md#s04-dice). Не сбрасывать. После выхода `q` или удержанием A повторный запуск `/run dice`. Работу от аккумулятора без USB проверить отдельно после показа.

Старый сервер на 8765 не перезапускали, он без установки. Новый UI собран отдельно; при согласованном рестарте пересобрать `studio/dist`, добавить `--with pyserial==3.5` к uv и `--install-port /dev/ttyACM0` к server.studio, без `--port`. Существующие пакеты видны в архиве, генерация заново не нужна.

## История · S02/S03 · 28.12.2026

Владелец подтвердил работу CardKB2. Старые поручения по S01 и описание SDK 0.1 ниже — история, не текущая задача. Плату в этом сеансе не трогали. Настройки OpenCode не связаны с провайдером Studio.

SDK 0.3: `sdk/studio.h`, `counter.c`, канонический `tools.hype.studio_manifest`, два места RAM по ID в обычной оболочке (`STUDIO_S01=0`). Сервер и Studio: fixture / OpenAI Responses / совместимый Chat Completions. [Условия прогона и результат](docs/TESTS.md#s02-s03-pc), [запуск](docs/STUDIO.md#studio-provider). Следующее: повторить браузерный тест с Chromium и Uvicorn, согласовать адрес, модель и бюджет, проверить один реальный ответ и скачанный HYPE через `make test-s02 S02_PACKAGE=/path/to/app.hype`. Не запрашивать ключ в чате. Передача из Studio на плату пока не реализована. Проверка нового SDK на StickS3 отдельно с разрешения владельца, без Flash.

Уточнение S03: владелец согласовал `https://ru.cheapvibecode.ru/v1`, `gpt-6.2-sol`, без денежного лимита, только для Studio. Проверено локально: TypeScript + Vite в `studio/dist`, TestClient `GET /` → 200 и `/studio/apps/config` → `compatible`, `/v1/chat/completions`, SDK 0.3, 32 задания, 16384 токена. Это технические пределы Studio. Реального POST не было; поддержка Chat Completions провайдером ещё не проверена. Владелец вводит `STUDIO_API_KEY` в терминале запуска.

**Обновление после запуска владельцем:** реальная генерация `dice` через этот compatible API подтверждена (`ready`, 31/32 заданий осталось). [Артефакт и тест Wasm3](docs/TESTS.md#dice-live). Следующий этап — предложение установки и S04 в RAM с согласия владельца. Текущий сервер без USB, не останавливать. Повторный платный запрос для проверки `dice` не нужен.

## История после репетиции защиты · 25.12.2026

Предыдущая S01-сессия ждала сопряжения; мост остановлен перед RAM-загрузкой обычного профиля. Сейчас на StickS3 в RAM обычный профиль (`STUDIO_S01=0`, `CARDKB2_POWER=1`, без хранилища); `ram-shell` и `demo-chat` прошли, CALC 0.1.1 и SNAKE 0.1.0 установлены. API и USB-клиенты остановлены, CardKB2 ответила `0x5F ACK`, физические нажатия не проверены. Не сбрасывать до показа. Команды, UUID и SHA-256 — в [быстрой инструкции защиты](docs/DEFENSE-QUICKSTART.md#репетиция-25122026). Состояние S01 ниже — историческое, не текущий RAM-сеанс.

StickS3 rev 0.2, Ubuntu, ветка `main`. Защита запланирована на 25.12. Владелец подтвердил минимальный сценарий. Сверить `git status -sb` и `git log -1 --oneline`. Не трогать пользовательский `.gitignore` в индексе, фотографии и локальные конфиги. Без sudo, push, Aider и Kaminet.

## Срез 25.12.2026 · S01 CardKB2 и S03 API приложений

### Плата, сеанс и ограничения

- StickS3 rev 0.2, USB `303a:1001`, `/dev/ttyACM0` (симлинк `usb-Espressif_USB_JTAG_serial_debug_unit_1C:E4:CB:63:A1:6C-if00`), MAC `1c:e4:cb:63:a1:6c`.
- На плате в RAM сейчас `ca6a9162e7987435e94a0d74d74f75e54b00c1e7ca0b3b73bcb88c1330237a29`; сеанс `paired LOCAL`, WS `ready=true`, `cardkb2_probe=true`; ранее подтверждены `browser #2 shown`, `cardkb2 #1 shown` и S01-ответы #1/#2/#3, включая `/ai Привет` с переключением RU.
- Мост на 8765 запущен PID `60292`: `/tmp/opencode/studio-tools/venv/bin/python -m server.studio --port /dev/ttyACM0` (без `--probe-cardkb2`). Не открывать второй клиент USB, не останавливать и не сбрасывать без согласования.
- На ПК собран новый RAM-кандидат `build/respect.bin` SHA-256 `41714bb5a01a6f02235c4aaec8ee697faed494b8ddf3b8ae88fd60d118745c68` с ускоренным восстановлением I²C. На плату он ещё не загружался. Flash, eFuse, Secure Boot и Flash Encryption не изменялись; запрет владельца сохраняет силу.

### CardKB2 · ускорение после сбоя

- Восстановление шины реализовано в `drivers/sticks3/cardkb2.c`, `hal/cardkb2.h`, `kernel/cardkb2_poll.h`, `tests/cardkb2_bus.c`: при ошибке чтения выполняются тактирующие импульсы, проверка ACK и повтор чтения. Диагностика в ответе: `CardKB2: 0x5F error <first> <last> <tick> clear <attempts> <verified>`; `clear` — счётчики очисток, `verified` — успешных проверок.
- На ПК пройдены ASan/UBSan и fake GPIO; на плате ранее подтверждено восстановление без `Fn+Sym+1` (`clear 1 1`, затем `clear 2 2`). Наблюдалось `release → sda`, `preempted=false`; причина удержания SDA после NACK мастера не установлена.
- Тайминги на ПК (`build/test-cardkb2-bus-s01 --timing`): до ускорения `retry=250000 verify=250000`, `key-ready=500335 us`; после `retry=3000 verify=3000`, `key-ready=6335 us`. При стойкой ошибке сохраняется backoff 250 мс (`250000/250000/250000`), обычный idle/key — `10000 us`.
- Не закрыто: загрузить `41714bb5…` в RAM с согласия владельца и на физической плате проверить ввод без `Fn+Sym+1`, отсутствие пропусков/дублей и счётчики кнопкой «Проверить CardKB2». Без этого ускорение подтверждено только на ПК.

### S03 · приложения через FastAPI Studio

- Сервер:
  - `server/app_builder.py` — `generate(prompt, *, api_key, model, max_output_tokens)` через Responses API OpenAI (`store:false`, без redirect/proxy), `build(source, app_id, stage) -> (wasm, hype)` через Docker Zig, проверка размера/пакета; `BuilderError` с кодами (`INVALID_INPUT`, `PROVIDER_*`, `COMPILE_*`, `VALIDATION_FAILED`, `PACKAGE_*`, `BUILD_FAILED`).
  - `server/app_validation.py` — `validate(wasm: bytes)` через Wasmtime: размер 8..4096 байт, запрет start-секции, `consume_fuel=1_000_000`, лимиты памяти 64 КиБ/таблицы/инстансы, разрешены только импорты `respect.os_clear` (`i32→i32`) и `respect.os_present` (`()→i32`), экспорты `app_start`, `app_event`, `app_stop`; проверка запуска, событий `+ - r`, наличия `os_clear`/`os_present`. При ошибке — `ValueError`.
  - `server/apps.py` — FastAPI-роуты `GET /studio/apps/config`, `POST /studio/apps` (202, JSON `app_id`, `client_id` UUIDv4, `prompt` 1..2000), `GET /studio/apps/{client_id}`, `/source`, `/package`. Проверяются `Host`, `Origin`, заголовок `X-RespectOS-Studio: 1`; стадии `queued → generating → compiling → validating → packaging → ready|failed`, `stages` накапливается; лимит `max_jobs`; атомарная публикация `app.c`, `app.wasm`, `app.hype`, `record.json` в `~/.local/state/respectos/studio-apps` (каталог 700, файлы 600); режимы `fixture` (эталонный `sdk/examples/probe.c`) и `openai` (требуется `X-RespectOS-Model`, ключ из `OPENAI_API_KEY`, модель/лимит токенов явно). Идентификаторы `calc`, `snake`, `probe` запрещены.
  - `server/studio.py` — в `create_app(..., apps=None)` подключается `apps.attach`; добавлены CLI `--apps fixture|openai`, `--max-jobs`, `--max-output-tokens`, `--model`; `--port` теперь необязателен для запуска только API приложений; при `port is not None` стартует USB-мост. `server/studio.mk` — цели `studio-apps`, `test-studio-apps`, `test-studio-apps-live`.
  - `server/apps_e2e.py` — заготовка изолированного fixture-сервера на `127.0.0.1:18766`, сборки `studio/dist` во временный каталог, запуска `apps.spec.mjs` и проверки HYPE через `tools.hype.unpack`.
- Фронтенд:
  - `studio/src/apps.ts`, `studio/src/AppsPanel.tsx` и вкладка «Приложения» в Studio: загрузка config, ввод `app_id`/описания, подтверждение отправки в OpenAI, опрос задания, отображение стадий/ошибок, скачивание C и HYPE. В `apps.ts` добавлен заголовок `X-RespectOS-Model`.
  - `studio/e2e/apps.spec.mjs` — сценарий для fixture API на 18766 (ещё не запускался).
- Проверки:
  - `RESPECT_TEST_DOCKER=1 uv run --offline --no-project --with ziglang==0.13.0 --with wasmtime==30.0.0 --with httpx python -B -m unittest -v server.test_app_builder` — **6 тестов OK** (включая реальную Docker-сборку; 1.922 с).
  - `npm exec --offline --no -- tsc --noEmit` и `vite build --outDir /tmp/opencode/studio-check-dist` в `studio/` — **OK**. Сборка в `studio/dist` сделана ранее (12:17) и не содержит последних правок вкладки «Приложения»; перед e2e её нужно пересобрать.
  - Ранее в сессии проходили `server.test_studio` (25 тестов), UI-тесты (23), PTY e2e на 18765. После добавления `apps.py`/`studio.mk`/`apps_e2e.py` эти прогоны не повторялись.
- Не закрыто:
  - `server/test_apps.py` отсутствует, хотя на него ссылается `server/studio.mk`; HTTP-роуты `/studio/apps*` и `Settings`/`apps.attach` тестами ещё не покрыты.
  - `server/apps_e2e.py` и `studio/e2e/apps.spec.mjs` не запускались; fixture-сервер на 18766 не поднимался. Для них нужны `PLAYWRIGHT_BROWSERS_PATH=/tmp/opencode/studio-tools/browsers`, `PATH` с node/npm из `/tmp/opencode/studio-tools` и Python с fastapi/uvicorn/httpx/websockets/wasmtime/ziglang.
  - Реальный платный запрос к OpenAI не выполнялся; ключ только у владельца, модель и бюджет нужно согласовать.
  - До подтверждения на ПК и плате S03 и S01 остаются открытыми. Следующая воспроизводимая проверка: дописать `server/test_apps.py`, поднять изолированный fixture API на 18766 и прогнать `apps.spec.mjs`, затем с согласия владельца загрузить `41714bb5…` в RAM и проверить CardKB2 на плате.

## Стартовое поручение для нового чата

**S01 · текущее состояние:** `ca6a9162…` загружен в RAM StickS3, Studio обновлена, `ready=true`. После старого `release → sda` новый образ показал ACK и `attempts=1 verified=1` уже при запуске. Не открывать второй клиент USB. Сверить код, подтвердить на CardKB2 и в Studio. Проверить ввод без `Fn + Sym + 1`, пропуски и дубли, повторно снять счётчики кнопкой «Проверить CardKB2». См. [журнал](docs/TESTS.md#s01-pc).

**S01 · предыдущая RAM-сессия:** `browser #2 shown` и `cardkb2 #1 shown` подтверждены владельцем на LCD. После пропажи ввода и повторного `Fn + Sym + 1` прошли `/ai test` и `add 10 20` → `30`. Причина сбоя ввода не установлена. Далее проверить неизвестный ввод в LOCAL, точный текст `Привет` и LCD для #3, сопоставление USB/WS и USB-resume без дублирования.

**ПК:** ROSP/1 принят. `npm` не в штатном PATH; для повтора `export PATH="/tmp/opencode/studio-tools/node/bin:/tmp/opencode/studio-tools/npm/bin:$PATH" PLAYWRIGHT_BROWSERS_PATH=/tmp/opencode/studio-tools/browsers STUDIO_PYTHON=/tmp/opencode/studio-tools/venv/bin/python` либо установить инструменты по [README](studio/README.md). S01 не закрыт.

Начни с P0/S01: сверь состояние Git и документы Studio/S01. Сверь общий формат `ROSP/1` с архитектором, затем раздели работу: Sol `developer-2` — ядро, SDK, Wasm3 и устройство; Terra `developer-1` — USB-мост, FastAPI и серверная сборка; Sol `developer-3` — фронтенд и интеграция.

Найди первый неподтверждённый участок цепочки **CardKB2 → USB → FastAPI → браузер Studio → тестовый ответ на LCD** и начни с проверки на ПК. S01 — без GPT и записи во Flash. Не запрашивай ключ в чате: он есть только у владельца. Затем — полный P0 с реальным GPT и запуском HYPE в RAM; прошивка отложена до завершения P0 и P1.

## Аппаратные проверки, оставшиеся открытыми

1. **T04 · CardKB2 возобновлён, остаётся открытым.** Сборки и тесты на ПК прошли, включая переключение `CARDKB2_POWER=0 → 1 → 0` с возвратом идентичных образов и сборку с `STORAGE_WRITE=1`. На `91a5815` команда `sg dialout -c 'make -s CARDKB2_POWER=1 STORAGE_OFFSET= STORAGE_WRITE=0 ram-t02 PORT=/dev/ttyACM0'` успешно загрузила образ в RAM без записи во Flash. SHA-256 `build/respect.bin`: `b8ddac786d0a3667446f67ff51d4fefd30d0e9c74aa09e48d38c0555474c62f3`. В логе: `HEAP`, `LCD: 240x135 sent`, T02 `0x11 → 0x21`. После повторного открытия USB четыре запроса `0x1e` и команда `/info` остались без ответа; это не доказывает NACK. После повторной загрузки того же образа `91a5815` с `CARDKB2_POWER=1` в RAM и отключения USB без сброса владелец подтвердил работу StickS3 и CardKB2 от аккумулятора и вывод `info` на экране по запросу с клавиатуры. Холодного старта и записи во Flash не было. Осталось проверить EN/RU, стирание, кнопки и резервный ввод без клавиатуры по [T04](docs/TESTS.md#t04--cardkb2--25122026).
2. T09: при отключённом ПК проверить холодный старт от аккумулятора, CALC и управление SNAKE. Отдельно повторить полный [сценарий защиты](docs/DEFENSE.md) с актуальным USB-портом. Результаты записать в [чек-лист](docs/TESTS.md#чек-лист).
3. На плате остаются непроверенными `/rollback snake`, новый вывод `ACTIVE` и восстановление после ошибки чтения. Не повторять установку и прошивку без необходимости.

## Что подтверждено

- StickS3 загружается из Flash и восстанавливает CALC 0.1.1 и SNAKE 0.1.0. Проверены запись CALC через SPI1, откат до 0.1.0 без изменения SNAKE и повторная установка 0.1.1 (`/calc 7 ^ 2` → `49`). Владелец запускал Snake без ПК после двух перезапусков. Это не полная проверка T09.
- `demo-chat` один раз прошёл генерацию, установку, отказ, повтор и игру. На ПК для реализации отката (`a16fc99`) пройдены `make -s test-storage test-shell test-vm`, `make -s -f tests/storage_vm.mk test-storage-vm` с Wasm3 и `make -s STORAGE_OFFSET=0x538000 STORAGE_WRITE=1 all test-t01-host`. Это не прошивка платы.
- T06: после ревью на ПК прошли тесты публикации и архива, а также реальная локальная модель и Docker Zig через прямой вызов `server.api` на временном ROOT, включая дочерний calc и snake; условия и команды в [T06](docs/TESTS.md#t06--локальная-генерация-и-обновление--21122026). Это не HTTP, USB или показ; T06 открыт.

**Flash (отложено до завершения P0 и P1):** разрешение T09 относится только к исходному StickS3. Перед записью сверить ROM, MAC, размер и защиту, сохранить свежий полный снимок 8 МиБ вне Git, проверить SHA-256 и `verify_flash` по [RESTORE](docs/RESTORE.md). Для записи банков допустим только `0x538000`. Не изменять eFuse, Secure Boot и Flash Encryption, включая автоматические изменения.
