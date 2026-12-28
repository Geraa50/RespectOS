import { createHash, randomUUID } from 'node:crypto'
import { readFile } from 'node:fs/promises'
import { expect, test } from '@playwright/test'

const origin = 'http://127.0.0.1:18766'

test.use({ browserName: 'chromium', acceptDownloads: true, viewport: { width: 390, height: 844 } })

test('изолированный fixture: явный запрос без платы, готовое задание и два скачивания', async ({ page }) => {
  test.setTimeout(90_000)
  const requests = []
  page.on('request', request => {
    if (request.url().startsWith(`${origin}/studio/apps`)) requests.push(request)
  })

  await page.goto(origin)
  await expect(page.getByRole('heading', { name: 'Запросы S01' })).toBeVisible()
  expect(requests).toHaveLength(0)
  await page.getByRole('button', { name: 'Приложения', exact: true }).click()
  await expect(page.getByText('fixture · без модели.', { exact: true })).toBeVisible()
  await expect(page.getByText('sdk/examples/counter.c', { exact: true })).toBeVisible()
  await expect(page.getByRole('checkbox', { name: /Подтверждаю отправку/ })).toHaveCount(0)
  await expect(page.getByRole('heading', { name: 'Запросы S01' })).toBeHidden()
  const submit = page.getByRole('button', { name: 'Собрать приложение' })
  const id = page.getByLabel('Идентификатор приложения')
  const description = page.getByLabel('Описание приложения')
  const source = page.getByRole('link', { name: 'Скачать исходник C' })
  const hype = page.getByRole('link', { name: 'Скачать пакет HYPE' })
  const appId = `studio_e2e_${randomUUID().replaceAll('-', '')}`
  const prompt = 'Пробное приложение SDK для изолированного fixture API.'
  const posts = () => requests.filter(request => request.method() === 'POST')

  await expect(source).toHaveCount(0)
  await expect(hype).toHaveCount(0)
  await description.fill(prompt)
  await id.fill('snake')
  await expect(submit).toBeDisabled()
  await id.fill(appId)
  await expect(submit).toBeEnabled()
  await id.press('Enter')
  expect(posts()).toHaveLength(0)

  const responsePromise = page.waitForResponse(response => response.url() === `${origin}/studio/apps` && response.request().method() === 'POST', { timeout: 75_000 })
  await submit.click()
  const response = await responsePromise
  expect([200, 202]).toContain(response.status())
  const { client_id: clientId, stage } = await response.json()
  expect(posts()[0].postDataJSON()).toEqual({ app_id: appId, prompt, client_id: clientId })
  expect(clientId).toMatch(/^[a-f0-9]{8}-[a-f0-9]{4}-4[a-f0-9]{3}-[89ab][a-f0-9]{3}-[a-f0-9]{12}$/i)

  const jobPath = `/studio/apps/${clientId}`
  await expect(page.getByText('Статус: Готово', { exact: true })).toBeVisible({ timeout: 75_000 })
  await expect(page.getByRole('list', { name: 'Этапы задания' }).getByRole('listitem')).toHaveText([
    'В очереди', 'Подготовка исходника C', 'Компиляция C → WASM', 'Проверка WASM', 'Упаковка HYPE', 'Готово',
  ])
  if (stage !== 'ready') {
    expect(requests.some(request => request.method() === 'GET' && request.url() === `${origin}${jobPath}`)).toBe(true)
  }
  for (const [link, endpoint, extension] of [[source, 'source', 'c'], [hype, 'package', 'hype']]) {
    await expect(link).toHaveAttribute('href', `${jobPath}/${endpoint}`)
    const [download] = await Promise.all([page.waitForEvent('download'), link.click()])
    expect(download.url()).toBe(`${origin}${jobPath}/${endpoint}`)
    expect(await download.failure()).toBeNull()
    expect(download.suggestedFilename()).toBe(`${appId}.${extension}`)
    const data = await readFile(await download.path())
    if (endpoint === 'source') {
      expect(data.equals(await readFile(new URL('../../sdk/examples/counter.c', import.meta.url)))).toBe(true)
    } else {
      expect(data.subarray(0, 4).toString('ascii')).toBe('HYPE')
      await expect(page.getByText(`Размер: ${data.length} байт`, { exact: true })).toBeVisible()
      await expect(page.getByText(createHash('sha256').update(data).digest('hex'), { exact: true })).toBeVisible()
    }
  }
  expect(posts()).toHaveLength(1)
  for (const request of requests) {
    const isDownload = /\/(source|package)$/.test(request.url())
    expect(await request.headerValue('X-RespectOS-Studio')).toBe(isDownload ? null : '1')
    expect(await request.headerValue('X-RespectOS-Model')).toBeNull()
    expect(await request.headerValue('X-RespectOS-Provider')).toBeNull()
  }
})
