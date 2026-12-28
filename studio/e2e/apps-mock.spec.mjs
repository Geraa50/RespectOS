import { readFile } from 'node:fs/promises'
import { createServer } from 'node:http'
import { resolve } from 'node:path'
import { fileURLToPath } from 'node:url'
import { expect, test as base } from '@playwright/test'

const dist = process.env.STUDIO_TEST_DIST || fileURLToPath(new URL('../dist', import.meta.url))
const stages = ['queued', 'generating', 'compiling', 'validating', 'packaging', 'ready']

const test = base.extend({
  downloads: async ({}, use) => {
    // Chromium can bypass page routes for downloads.
    const files = new Map()
    const server = createServer((request, response) => {
      const file = files.get(request.url)
      if (request.method !== 'GET' || !file) return response.writeHead(404).end()
      response.writeHead(200, { 'Content-Type': 'application/octet-stream',
        'Content-Disposition': `attachment; filename="${file.name}"` }).end(file.body)
    })
    await new Promise(resolve => server.listen(0, '127.0.0.1', resolve))
    try { await use({ files, origin: `http://127.0.0.1:${server.address().port}` }) }
    finally { await new Promise(resolve => server.close(resolve)) }
  },
})

async function mockStudio(page, config, apps, origin = 'http://127.0.0.1:18767') {
  await page.routeWebSocket('**/studio/ws', ws => {
    ws.send(JSON.stringify({ v: 1, type: 'snapshot', sid: null, usb: 'disconnected', mode: null, statuses: [] }))
  })
  await page.route('**/*', async route => {
    const url = new URL(route.request().url())
    if (url.origin !== origin) return route.abort()
    const path = url.pathname === '/' ? '/index.html' : url.pathname
    if (path === '/studio/apps/config') return route.fulfill({ json: config })
    if (path.startsWith('/studio/apps')) return apps(route, path)
    if (path !== '/index.html' && !/^\/assets\/[\w-]+\.(js|css)$/.test(path)) return route.fulfill({ status: 404 })
    const type = { html: 'text/html', js: 'text/javascript', css: 'text/css' }[path.split('.').at(-1)]
    await route.fulfill({ contentType: type, body: await readFile(resolve(dist, `.${path}`)) })
  })
  await page.goto(origin)
  await page.getByRole('button', { name: 'Приложения', exact: true }).click()
}

for (const backend of ['openai', 'compatible']) {
  test(`${backend}: согласие на один POST, статусы и результат из API`, async ({ page, downloads }) => {
    const success = backend === 'openai'
    const config = { backend, sdk: '0.3', model: success ? 'test-model' : 'test/model', max_jobs: 3, remaining: 2, max_output_tokens: 512,
      provider_url: success ? 'https://openai.invalid/v1/responses' : 'https://compatible.invalid/v1/chat/completions' }
    const posts = []
    let identity
    let stage = 'queued'
    const sampleC = 'int app_start(void) { return 0; }\n'
    const sampleHype = Buffer.from('HYPE mock download, not a real package')
    const job = () => ({ ...identity, backend, stage,
      stages: stage === 'failed' ? ['queued', 'generating', 'failed'] : stages.slice(0, stages.indexOf(stage) + 1),
      error: stage === 'failed' ? 'PROVIDER_INCOMPLETE' : null,
      bytes: stage === 'ready' ? sampleHype.length : null, sha256: stage === 'ready' ? 'a'.repeat(64) : null })
    await mockStudio(page, config, async (route, path) => {
      const request = route.request()
      if (path === '/studio/apps' && request.method() === 'POST') {
        posts.push(request)
        const { app_id, client_id } = request.postDataJSON()
        identity = { app_id, client_id }
        return route.fulfill({ status: 202, json: job() })
      }
      if (path === `/studio/apps/${identity?.client_id}` && request.method() === 'GET') return route.fulfill({ json: job() })
      if (downloads.files.has(path)) return route.continue()
      return route.fulfill({ status: 404 })
    }, downloads.origin)
    const submit = page.getByRole('button', { name: 'Сгенерировать C и собрать приложение' })
    const consent = page.getByRole('checkbox', { name: /Подтверждаю отправку/ })
    const description = page.getByLabel('Описание приложения')
    const id = page.getByLabel('Идентификатор приложения')
    const source = page.getByRole('link', { name: 'Скачать исходник C' })
    const hype = page.getByRole('link', { name: 'Скачать пакет HYPE' })
    const history = page.getByRole('list', { name: 'Этапы задания' }).getByRole('listitem')
    await expect(consent).toHaveAccessibleDescription(/Адрес провайдера:.*Модель:.*Лимит токенов ответа: 512/)
    await expect(page.getByText(config.provider_url, { exact: true })).toBeVisible()
    await expect(page.getByText(config.model, { exact: true })).toBeVisible()
    await expect(page.getByText('os_text', { exact: true })).toBeVisible()
    await expect(page.getByText('os_number', { exact: true })).toBeVisible()
    await expect(page.getByText(/8 строк по 24 символа ASCII/)).toBeVisible()
    await id.fill('test_app')
    await description.fill('Счётчик')
    await expect(submit).toBeDisabled()
    await consent.check()
    await expect(submit).toBeEnabled()
    await description.fill('Счётчик с клавишами + и -')
    await expect(consent).not.toBeChecked()
    await expect(submit).toBeDisabled()
    await consent.check()
    await id.fill('test_counter')
    await expect(consent).not.toBeChecked()
    await expect(submit).toBeDisabled()
    await consent.check()
    await id.press('Enter')
    expect(posts).toHaveLength(0)
    await submit.click()
    await expect(history).toHaveText(['В очереди'])
    expect(posts).toHaveLength(1)
    expect(posts[0].postDataJSON()).toEqual({ app_id: 'test_counter', client_id: identity.client_id, prompt: 'Счётчик с клавишами + и -' })
    expect(await posts[0].headerValue('X-RespectOS-Studio')).toBe('1')
    expect(await posts[0].headerValue('X-RespectOS-Model')).toBe(config.model)
    expect(await posts[0].headerValue('X-RespectOS-Provider')).toBe(config.provider_url)
    stage = 'generating'
    await expect(history).toHaveText(['В очереди', 'Подготовка исходника C'])
    await expect(source).toHaveCount(0)
    await expect(hype).toHaveCount(0)
    if (success) {
      stage = 'packaging' // The next response may include stages faster than the poll interval.
      await expect(history).toHaveText(['В очереди', 'Подготовка исходника C', 'Компиляция C → WASM', 'Проверка WASM', 'Упаковка HYPE'])
      await expect(hype).toHaveCount(0)
      downloads.files.set(`/studio/apps/${identity.client_id}/source`, { name: `${identity.app_id}.c`, body: sampleC })
      downloads.files.set(`/studio/apps/${identity.client_id}/package`, { name: `${identity.app_id}.hype`, body: sampleHype })
      stage = 'ready'
      await expect(source).toHaveAttribute('href', `/studio/apps/${identity.client_id}/source`)
      await expect(hype).toHaveAttribute('href', `/studio/apps/${identity.client_id}/package`)
      for (const [link, ext, body] of [[source, 'c', sampleC], [hype, 'hype', sampleHype]]) {
        const [download] = await Promise.all([page.waitForEvent('download'), link.click()])
        expect(download.suggestedFilename()).toBe(`${identity.app_id}.${ext}`)
        expect(await readFile(await download.path())).toEqual(Buffer.from(body))
      }
      await expect(page.getByText(/Скачивание не устанавливает приложение/)).toBeVisible()
      await expect(page.getByText(/Этот сервер не поддерживает API установки/)).toBeVisible()
      await expect(page.getByRole('button', { name: 'Установить в RAM и запустить' })).toHaveCount(0)
    } else {
      stage = 'failed'
      await expect(page.getByText('Ошибка задания: PROVIDER_INCOMPLETE')).toBeVisible()
      await expect(history).toHaveText(['В очереди', 'Подготовка исходника C', 'Сборка не завершена'])
      await expect(source).toHaveCount(0)
      await expect(hype).toHaveCount(0)
    }
    await expect(consent).toBeEnabled()
    await expect(consent).not.toBeChecked()
    await expect(submit).toBeDisabled()
    expect(posts).toHaveLength(1)
  })
}

test('неподтверждённый приём и ошибка опроса: повторяется только GET статуса', async ({ page }) => {
  const config = { backend: 'fixture', sdk: '0.3', model: null, provider_url: null, max_output_tokens: 0, max_jobs: 3, remaining: 2 }
  const posts = []
  const polls = []
  await mockStudio(page, config, async (route, path) => {
    const req = route.request()
    if (req.method() === 'POST') { posts.push(req); return route.abort() }
    if (path === '/studio/apps/device') return route.fulfill({ status: 404 })
    polls.push(path)
    return route.fulfill({ status: 503, json: { detail: 'BUSY' } })
  })
  await page.getByLabel('Идентификатор приложения').fill('uncertain')
  await page.getByLabel('Описание приложения').fill('Описание')
  await page.getByRole('button', { name: 'Собрать приложение' }).click()
  await expect(page.getByText(/Приём запроса не подтверждён/)).toBeVisible()
  await expect(page.getByText(/Не удалось получить статус: HTTP 503 · BUSY/)).toBeVisible()
  await page.getByRole('button', { name: 'Повторить проверку статуса' }).click()
  await expect.poll(() => polls.length).toBe(2)
  expect(posts).toHaveLength(1)
  const path = `/studio/apps/${posts[0].postDataJSON().client_id}`
  expect(polls).toEqual([path, path])
  await expect(page.getByRole('link', { name: /Скачать/ })).toHaveCount(0)
})

test('HTTP 409: актуальный адрес и лимит требуют нового согласия', async ({ page }) => {
  const config = { backend: 'compatible', sdk: '0.3', model: 'test/model', max_jobs: 1, remaining: 1,
    provider_url: 'https://previous.invalid/v1/chat/completions', max_output_tokens: 512 }
  let posts = 0
  await mockStudio(page, config, async route => {
    if (route.request().method() === 'GET') return route.fulfill({ status: 404 })
    expect(route.request().method()).toBe('POST')
    posts++
    config.provider_url = 'https://updated.invalid/v1/chat/completions'
    config.max_output_tokens = 256
    await route.fulfill({ status: 409, json: { detail: 'PROVIDER_CONFIRMATION_REQUIRED' } })
  })
  await page.getByLabel('Идентификатор приложения').fill('changed_config')
  await page.getByLabel('Описание приложения').fill('Описание')
  const consent = page.getByRole('checkbox', { name: /Подтверждаю отправку/ })
  const submit = page.getByRole('button', { name: 'Сгенерировать C и собрать приложение' })
  await consent.check()
  await submit.click()
  await expect(page.getByRole('alert')).toHaveText('Сервер отклонил запрос: HTTP 409 · PROVIDER_CONFIRMATION_REQUIRED')
  await expect(page.getByText(config.provider_url, { exact: true })).toBeVisible()
  await expect(consent).toHaveAccessibleDescription(/Лимит токенов ответа: 256/)
  await expect(consent).not.toBeChecked()
  await expect(submit).toBeDisabled()
  expect(posts).toBe(1)
})

const fixture = { backend: 'fixture', sdk: '0.3', model: null, provider_url: null, max_output_tokens: 0, max_jobs: 3, remaining: 2 }
const archived = { client_id: '6bab956b-0be8-4353-94fc-6ea66a780f34', app_id: 'archive_counter', sha256: 'a'.repeat(64), bytes: 42 }
const running = pkg => ({ stage: 'running', app_id: pkg.app_id, sha256: pkg.sha256 })
const installButton = page => page.getByRole('button', { name: 'Установить в RAM и запустить', exact: true })
const confirmInstall = page => page.getByRole('button', { name: 'Подтвердить установку и запуск', exact: true })

test('RAM: архив без текущего задания, обновление, отмена и один подтверждённый запуск', async ({ page }) => {
  const updated = { ...archived, sha256: 'b'.repeat(64), bytes: 43 }
  const requests = []
  let release
  const responseGate = new Promise(resolve => { release = resolve })
  let devices = 0
  await mockStudio(page, fixture, async (route, path) => {
    const request = route.request()
    requests.push(`${request.method()} ${path}`)
    expect(await request.headerValue('X-RespectOS-Studio')).toBe('1')
    expect(await request.headerValue('X-RespectOS-Model')).toBeNull()
    expect(await request.headerValue('X-RespectOS-Provider')).toBeNull()
    if (path === '/studio/apps/device') return route.fulfill({ json: { enabled: true, packages: [devices++ ? updated : archived] } })
    expect(path).toBe(`/studio/apps/${updated.client_id}/install`)
    expect(await request.headerValue('Origin')).toBe(new URL(page.url()).origin)
    expect(request.postDataJSON()).toEqual({ sha256: updated.sha256, run: true })
    await responseGate
    await route.fulfill({ json: running(updated) })
  })
  await expect(page.getByRole('list', { name: 'Пакеты для запуска' })).toContainText(archived.sha256)
  await page.getByRole('button', { name: 'Обновить список пакетов' }).click()
  await expect(page.getByRole('list', { name: 'Пакеты для запуска' })).toContainText(updated.sha256)
  await installButton(page).click()
  const confirmation = page.getByRole('group', { name: 'Подтвердите установку в RAM и запуск' })
  for (const value of [updated.client_id, updated.app_id, updated.sha256]) await expect(confirmation).toContainText(value)
  expect(requests).toEqual(['GET /studio/apps/device', 'GET /studio/apps/device'])
  await confirmation.getByRole('button', { name: 'Отмена' }).click()
  await expect(confirmation).toHaveCount(0)
  await installButton(page).click()
  try {
    await confirmInstall(page).click()
    await expect(page.getByText(/Ожидаем подтверждение установки и запуска/)).toBeVisible()
    await expect(confirmInstall(page)).toHaveCount(0)
    await expect(installButton(page)).toBeDisabled()
    await expect(page.getByText(/Сервер подтвердил запуск/)).toHaveCount(0)
  } finally { release() }
  await expect(page.getByText(/Сервер подтвердил запуск в RAM.*не проверка LCD.*всё ещё работает/)).toBeVisible()
  expect(requests).toEqual(['GET /studio/apps/device', 'GET /studio/apps/device', `POST /studio/apps/${updated.client_id}/install`])
})

test('RAM: текущий ready доступен без записи в загруженном списке', async ({ page }) => {
  let current
  const requests = []
  await mockStudio(page, fixture, (route, path) => {
    const request = route.request()
    requests.push(`${request.method()} ${path}`)
    if (path === '/studio/apps/device') return route.fulfill({ json: { enabled: true, packages: [] } })
    if (path === '/studio/apps') {
      const { client_id, app_id } = request.postDataJSON()
      current = { ...archived, client_id, app_id }
      return route.fulfill({ json: { ...current, backend: 'fixture', stage: 'ready', stages, error: null } })
    }
    expect(path).toBe(`/studio/apps/${current.client_id}/install`)
    expect(request.postDataJSON()).toEqual({ sha256: current.sha256, run: true })
    return route.fulfill({ status: 409, json: { detail: 'SHA_MISMATCH' } })
  })
  await expect(installButton(page)).toHaveCount(0)
  await page.getByLabel('Идентификатор приложения').fill('current_counter')
  await page.getByLabel('Описание приложения').fill('Счётчик')
  await page.getByRole('button', { name: 'Собрать приложение' }).click()
  await expect(page.getByRole('listitem').filter({ hasText: 'Текущая сборка' })).toContainText('current_counter')
  await installButton(page).click()
  await confirmInstall(page).click()
  await expect(page.getByRole('alert')).toContainText('Запуск не подтверждён: HTTP 409 · SHA_MISMATCH')
  await expect(page.getByText(/Сервер подтвердил запуск/)).toHaveCount(0)
  await expect(page.getByText('Статус: Готово')).toBeVisible()
  expect(requests).toEqual(['GET /studio/apps/device', 'POST /studio/apps', `POST /studio/apps/${current.client_id}/install`])
})

for (const state of ['unsupported', 'disabled', 'network', 'wrong_sha']) {
  test(`RAM: ${state} не приводит к ложному успеху или дополнительным запросам`, async ({ page }) => {
    const requests = []
    const disabled = state === 'unsupported' || state === 'disabled'
    await mockStudio(page, fixture, (route, path) => {
      requests.push(`${route.request().method()} ${path}`)
      if (path === '/studio/apps/device') {
        if (state === 'unsupported') return route.fulfill({ status: 404, json: { detail: 'UNKNOWN_JOB' } })
        return route.fulfill({ json: { enabled: !disabled, packages: disabled ? [] : [archived] } })
      }
      if (state === 'network') return route.abort()
      return route.fulfill({ json: { ...running(archived), sha256: 'f'.repeat(64) } })
    })
    if (disabled) {
      await expect(page.getByText(state === 'unsupported' ? /не поддерживает API установки/ : /отключена на сервере/)).toBeVisible()
      await expect(installButton(page)).toHaveCount(0)
    } else {
      await installButton(page).click()
      await confirmInstall(page).click()
      await expect(page.getByRole('alert')).toContainText('Запуск не подтверждён:')
      await expect(confirmInstall(page)).toHaveCount(0)
    }
    await expect(page.getByText(/Сервер подтвердил запуск/)).toHaveCount(0)
    expect(requests).toEqual(['GET /studio/apps/device', ...(disabled ? [] : [`POST /studio/apps/${archived.client_id}/install`])])
  })
}
