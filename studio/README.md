# RespectOS Studio · S01 / S03

## Запуск и проверка

Из корня репозитория, Node.js 22.13+ (ветка 22) или 24+:

```sh
npm --prefix studio ci
npm --prefix studio test
npm --prefix studio run build
npm --prefix studio audit
```

Terra раздаёт `studio/dist` через `python -m server.studio --port PATH`; открыть `http://127.0.0.1:8765/`. `PATH` — путь для моста, фронтенд порт не открывает. WebSocket `/studio/ws` использует тот же хост и порт; отдельный Vite-сервер не нужен. При работающем мосте браузер показывает USB отдельно от WS, не подменяет состояние платы и разрешает тестовую отправку только после сопряжения. История и черновик живут только в памяти вкладки. При обрыве WS Studio восстанавливает статусы из снимка по `client_id`, но ничего не переотправляет. Статус `shown` приходит от моста; `done` означает готовый ответ, но не показ на LCD.

Если мост объявляет `snapshot.cardkb2_probe: true`, в разделе «Устройство» появляется кнопка «Проверить CardKB2». Она доступна при свежем WS-снимке, состоянии `paired` и без активной заявки. Это разовая проверка статуса последнего чтения `0x5F`, отдельно от AI-заявок: ACK не гарантирует доставку клавиши. Studio показывает время получения результата. Если за 3 секунды ответ не пришёл, Studio показывает таймаут, а не ошибку чтения; автоповтора нет. При обрыве связи или смене `sid` результат очищается.

### Браузерные проверки для архитектора

```sh
npm --prefix studio exec -- playwright install chromium --only-shell
npm --prefix studio run test:e2e
STUDIO_PYTHON=/path/to/python npm --prefix studio run test:e2e:pty
make -s rosp-host
STUDIO_PYTHON=/path/to/python STUDIO_ROSP_HOST="$PWD/build/rosp-host" npm --prefix studio run test:e2e:rosp-host
```

- `test:e2e`: настоящий Chromium, собранный UI и локальная WS-фикстура. Проверяет оба источника, блокировку до сопряжения, различие `done`/`shown`, ошибки, лимит UTF-8 и оба исхода реконнекта (запись в снимке есть / нет).
- `test:e2e:pty`: настоящий Chromium и FastAPI-мост Terra с **виртуальным PTY** на отдельном `127.0.0.1:18765`. Его можно запустить, пока мост реальной платы работает на `8765`. Нужны Linux, свободный `18765` и Python с FastAPI, Uvicorn и поддержкой WebSocket (`uvicorn[standard]`). `STUDIO_PYTHON` по умолчанию — `python3`. Помимо сопряжения, заявок и восстановления WS без повторной отправки, тест проверяет диагностику CardKB2: одиночный `0x1e` в PTY и отображение ACK в Studio.
- `test:e2e:rosp-host`: по-прежнему использует `127.0.0.1:8765`, поэтому этот порт должен быть свободен. Вместо Python-имитации устройства — C-бинарник Sol `build/rosp-host --card-fd N`. Тест сам создаёт PTY для USB и отдельный канал для клавиш CardKB2. Сверяет код виртуального LCD с UI и подтверждает его кнопкой Studio и Enter на CardKB2. Проверяет локальный результат `add 6 7` → `13` в терминале без AI, отсутствие заявки до Enter и ответы `S01 OK #1` (CardKB2) / `S01 OK #2` (Studio) через события виртуального LCD на `stderr` и реальные протокольные `shown`. `STUDIO_ROSP_HOST` по умолчанию — `build/rosp-host` из корня репозитория.

Команды `npm run test:e2e*` перед тестом пересобирают `studio/dist`, даже если задана `STUDIO_TEST_DIST`. Чтобы вручную запустить только PTY-тест без пересборки и не менять `studio/dist`, укажите каталог с готовой сборкой и вызовите Playwright напрямую **из каталога `studio`**:

```sh
STUDIO_TEST_DIST=/path/to/built-ui STUDIO_PYTHON=/path/to/python \
  npm exec --offline --no -- playwright test pty.spec.mjs
```

Без `STUDIO_TEST_DIST` прямой запуск читает существующий `studio/dist`. С установленными зависимостями и Chromium внешняя сеть для теста не нужна.

По итогам ревью прошли **14 модульных тестов** и PTY-сценарий с диагностикой CardKB2 в headless Chromium на `18765`. Не все прежние тесты прогонялись заново. Виртуальный LCD проверяет программный вызов вывода, не физический экран. Аппаратная приёмка StickS3, CardKB2, USB и USB-resume остаётся отдельной задачей по [S01](../docs/STUDIO-S01.md#интерфейс-запуска-и-приёмка). Нет GPT или записи во Flash.

## S03 · генерация приложений

Вкладка «Приложения» читает `/studio/apps/config`: `backend`, `model`, `max_jobs`, `remaining`, `provider_url`, `sdk: "0.3"`, `max_output_tokens`. В `fixture` адрес и модель — `null`: сервер собирает `sdk/examples/counter.c`, не обращаясь к модели. В `openai` и `compatible` (Chat Completions) Studio показывает точный адрес, модель и лимит токенов ответа. После явного согласия Studio отправляет на **локальный** API описание и заголовки `X-RespectOS-Model` и `X-RespectOS-Provider`; менять описание или ID можно, но потребуется новое согласие. После сетевого сбоя Studio проверяет статус по исходному `client_id`, не повторяя POST.

Для SDK 0.3 экран — 8 строк по 24 печатных символа ASCII. Доступны `os_clear`, `os_present`, `os_text`, `os_number`; события клавиатуры — ASCII, `q` обрабатывает оболочка. Studio показывает только стадии из API. В состоянии `ready` можно скачать C и HYPE: это не установка и не запуск на плате.

**Браузерная имитация API** без FastAPI, компилятора, ключей и сети (из корня репозитория; Node, зависимости и Chromium уже установлены):

```sh
npm --prefix studio run build -- --outDir /tmp/studio-s03-dist
(cd studio && STUDIO_TEST_DIST=/tmp/studio-s03-dist \
  node node_modules/@playwright/test/cli.js test apps-mock.spec.mjs --output /tmp/studio-s03-playwright)
```

**Сквозной fixture** с настоящей сборкой: нужны свободный `127.0.0.1:18766`, сервер с контрактом SDK 0.3, `sdk/examples/counter.c`, Chromium и доступ к локальному Docker с уже загруженным образом сборщика. Из корня, с заранее установленными или закэшированными Python-зависимостями:

```sh
uv run --offline --no-project --with fastapi --with uvicorn --with httpx \
  --with websockets --with ziglang==0.13.0 --with wasmtime==30.0.0 \
  python -B -m server.apps_e2e
```

Runner проверяет контракт до POST, собирает UI во временный каталог, запускает fixture и имитацию API в Chromium и сверяет исходник и HYPE из временного архива. `PLAYWRIGHT_BROWSERS_PATH` можно указать, если Chromium установлен не в стандартном каталоге. Устройства и ключи не нужны.

## English

From the repository root, use Node.js 22.13+ (22.x) or 24+. Run `npm --prefix studio ci`, `npm --prefix studio test`, and `npm --prefix studio run build`. The Terra bridge serves the build at `http://127.0.0.1:8765/` with a same-origin `/studio/ws`. Studio reconnects and reads snapshots without resending requests. `done` is not proof of LCD display.

When the bridge advertises `snapshot.cardkb2_probe: true`, the Device panel offers **Check CardKB2** (`Проверить CardKB2`). It requires a fresh WebSocket snapshot, a paired device, and no active request. This is a one-off report of the last `0x5F` read, separate from AI requests: ACK does not guarantee delivery of a keypress. Studio shows when the result arrived. After 3 seconds without a reply, it reports a timeout, not a read error, and does not retry automatically. A disconnect or session ID change clears the result.

`test:e2e` runs against a local WebSocket fixture. `test:e2e:pty` runs the FastAPI bridge with a synthetic device on a Linux PTY at `127.0.0.1:18765`, so it can run alongside the physical board's bridge on port `8765`. The test checks that one `0x1e` byte goes to the PTY and Studio displays ACK. `test:e2e:rosp-host` still needs `127.0.0.1:8765` to be free. It uses the C host binary with a separate CardKB2 FD to verify pairing, submission with Enter, local arithmetic without AI traffic, and both replies on the virtual LCD. The bridge tests need Python with FastAPI and WebSocket-capable Uvicorn; `STUDIO_PYTHON` defaults to `python3`.

The `npm run test:e2e*` scripts rebuild `studio/dist` before running tests, even when `STUDIO_TEST_DIST` is set. To run just the PTY test against an existing build without changing `studio/dist`, use the direct Playwright command above from `studio` and set `STUDIO_TEST_DIST` to the build directory. If omitted, the direct run reads the existing `studio/dist`.

The review verified **14 unit tests** and the CardKB2 PTY scenario in headless Chromium on port `18765`. Not all earlier tests were rerun. These checks do not verify physical hardware or the physical LCD, use GPT, or write to flash.

S03 uses the local `/studio/apps` API. Both external backends require explicit consent for the displayed endpoint, model, and output token limit before each submission. Fixture mode builds `sdk/examples/counter.c` without a model. SDK 0.3 uses 8 rows of 24 ASCII characters and ASCII keys (`q` exits via the shell). The UI reports server stages and offers C and HYPE downloads, not device installation. The commands above show how to run Playwright with a mocked API or with the isolated real fixture server; neither requires provider keys or hardware.
