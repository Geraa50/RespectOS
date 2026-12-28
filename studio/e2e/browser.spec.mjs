import { createServer } from 'node:http'
import { readFile } from 'node:fs/promises'
import { test, expect } from '@playwright/test'
import { WebSocketServer } from 'ws'

const sid = '0123456789abcdef'
const event = (type, fields) => ({ v: 1, type, ...fields })
const snapshot = (usb, statuses = []) => event('snapshot', {
  sid: usb === 'disconnected' ? null : sid,
  usb, mode: usb === 'disconnected' ? null : 'LOCAL', statuses,
  ...(usb === 'pairing' ? { code: '0421' } : {}),
})

async function fixture() {
  const server = createServer(async (req, res) => {
    const path = req.url === '/' ? '/index.html' : req.url
    if (path !== '/index.html' && !/^\/assets\/[\w-]+\.(?:js|css)$/.test(path)) { res.writeHead(404).end(); return }
    const types = { js: 'text/javascript', css: 'text/css', html: 'text/html' }
    try {
      res.setHeader('Content-Type', `${types[path.split('.').at(-1)]}; charset=utf-8`)
      res.end(await readFile(new URL(`../dist${path}`, import.meta.url)))
    } catch { res.writeHead(404).end() }
  })
  await new Promise(resolve => server.listen(0, '127.0.0.1', resolve))
  const origin = `http://127.0.0.1:${server.address().port}`
  const wss = new WebSocketServer({ noServer: true })
  const messages = []
  const sockets = []
  let current = snapshot('disconnected')
  function send(message) { sockets.at(-1).send(JSON.stringify(message)) }
  server.on('upgrade', (req, socket, head) => {
    if (req.url !== '/studio/ws' || req.headers.origin !== origin) { socket.destroy(); return }
    wss.handleUpgrade(req, socket, head, ws => {
      sockets.push(ws)
      ws.on('message', data => messages.push(JSON.parse(data.toString())))
      send(current)
    })
  })
  return {
    origin, messages, sockets, send,
    update(next) { current = next; send(next) },
    disconnect(next) { current = next; sockets.at(-1).close() },
    async close() {
      for (const ws of wss.clients) ws.terminate()
      await new Promise(resolve => wss.close(resolve))
      await new Promise(resolve => server.close(resolve))
    },
  }
}

let bridge
test.beforeEach(async () => { bridge = await fixture() })
test.afterEach(async () => { await bridge.close() })

test('localhost: сопряжение, обе стороны, статусы LCD и восстановление без автоповтора', async ({ page }) => {
  const urls = new Set()
  page.on('request', request => urls.add(new URL(request.url()).origin))
  const wsUrls = new Set()
  page.on('websocket', ws => wsUrls.add(ws.url()))
  await page.goto(bridge.origin)
  const input = page.getByLabel('Текст тестового AI-запроса')
  const send = page.getByRole('button', { name: 'Отправить тестовый AI-запрос' })
  const pair = page.getByRole('button', { name: 'Подтвердить сопряжение' })
  const result = page.locator('#task .result')
  const journal = page.locator('#journal')
  await expect(page.getByText('WS: Подключён', { exact: true })).toBeVisible()
  await expect(page.getByText('USB: Отключён')).toBeVisible()
  await input.fill('Привет из Studio')
  await expect(send).toBeDisabled()
  bridge.update(snapshot('pairing'))
  await expect(page.getByText('0421', { exact: true })).toBeVisible()
  await pair.click()
  await expect.poll(() => bridge.messages).toEqual([event('pair.confirm', { sid })])
  await expect(send).toBeDisabled()
  await expect(pair).toBeDisabled()
  bridge.update(snapshot('paired'))
  await expect(page.getByText('Режим: LOCAL')).toBeVisible()
  await expect(page.getByText('0421', { exact: true })).toHaveCount(0)
  const request = { sid, id: 1, source: 'cardkb2' }
  bridge.send(event('ai.submitted', { ...request, text: 'Привет с CardKB2 <b>' }))
  const status = (request, state) => event('ai.status', { ...request, state, backend: 'stub' })
  bridge.send(status(request, 'accepted'))
  await expect(result).toHaveText('Принят')
  bridge.send(status(request, 'done'))
  await expect(result).toHaveText('Ответ готов')
  bridge.send(status(request, 'shown'))
  await expect(result).toHaveText('Показ подтверждён платой')
  await expect(page.getByText('Привет с CardKB2 <b>', { exact: true })).toBeVisible()
  await expect(journal).not.toContainText('Привет с CardKB2')
  await expect(journal).not.toContainText('0421')
  await input.fill('я'.repeat(61))
  await expect(send).toBeDisabled()
  await input.fill('Привет из Studio')
  await input.press('Enter')
  await expect(send).toBeDisabled()
  await input.fill('Привет из Studio')
  await send.click()
  await expect.poll(() => bridge.messages.length).toBe(2)
  const browser = bridge.messages[1]
  expect(browser).toEqual(event('ai.request', { sid, text: 'Привет из Studio', client_id: expect.stringMatching(/^[\da-f-]{36}$/) }))
  const browserRequest = { sid, id: 2, source: 'browser', client_id: browser.client_id }
  bridge.disconnect(snapshot('paired', [status(browserRequest, 'shown')]))
  await expect(result).toHaveText('Показ подтверждён платой')
  await expect.poll(() => bridge.sockets.length).toBe(2)
  await expect(send).toBeDisabled() // черновик очищен, повторять нечего
  expect(bridge.messages).toHaveLength(2)
  await input.fill('Следующая заявка')
  await send.click()
  await expect.poll(() => bridge.messages.length).toBe(3)
  expect(bridge.messages[2].client_id).not.toBe(browser.client_id)
  bridge.send(event('error', { code: 'BUSY', client_id: bridge.messages[2].client_id }))
  await expect(result).toHaveText('Ошибка (BUSY)')
  expect([...urls]).toEqual([bridge.origin])
  expect([...wsUrls]).toEqual([`${bridge.origin.replace('http:', 'ws:')}/studio/ws`])
})

test('отсутствие заявки в снимке не считается доставкой или автоповтором', async ({ page }) => {
  await page.goto(bridge.origin)
  await expect(page.getByText('USB: Отключён')).toBeVisible()
  bridge.update(snapshot('paired'))
  await page.getByLabel('Текст тестового AI-запроса').fill('Без статуса')
  await page.getByRole('button', { name: 'Отправить тестовый AI-запрос' }).click()
  await expect.poll(() => bridge.messages.length).toBe(1)
  bridge.disconnect(snapshot('paired'))
  await expect(page.locator('#task .result')).toHaveText('Сервер не подтвердил приём')
  expect(bridge.messages).toHaveLength(1)
})
