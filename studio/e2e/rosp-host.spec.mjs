import { spawn } from 'node:child_process'
import { once } from 'node:events'
import { createInterface } from 'node:readline'
import { setTimeout as delay } from 'node:timers/promises'
import { fileURLToPath } from 'node:url'
import { expect, test } from '@playwright/test'

const origin = 'http://127.0.0.1:8765'

function startPeer() {
  const peer = spawn(process.env.STUDIO_PYTHON || 'python3', ['-B', fileURLToPath(new URL('./rosp-host-peer.py', import.meta.url))], {
    stdio: ['pipe', 'pipe', 'inherit'],
  })
  const output = { usb: '', lcd: '' }
  let failure
  let stopping = false
  peer.on('error', error => { failure = error })
  peer.stdin.on('error', error => { failure ??= error })
  const stopped = once(peer, 'close').catch(error => { failure ??= error })
  peer.on('close', (code, signal) => {
    if (!stopping) failure ??= new Error(`rosp-host peer exited: ${signal ?? code}`)
  })
  createInterface({ input: peer.stdout }).on('line', line => {
    const { channel, data } = JSON.parse(line)
    if (channel === 'error') failure = new Error(data)
    else output[channel] += Buffer.from(data, 'base64').toString('latin1')
  })
  const check = () => { if (failure) throw failure }
  return {
    check,
    read(channel) { check(); return output[channel] },
    card(keys) { check(); peer.stdin.write(`${JSON.stringify(keys)}\n`) },
    async stop() { stopping = true; peer.stdin.end(); await stopped },
  }
}

test('Chromium ↔ мост Terra ↔ PTY ↔ rosp-host: CardKB2 Enter, локальная команда и виртуальный LCD', async ({ page }) => {
  test.setTimeout(30000)
  const peer = startPeer()
  const received = []
  const sent = []
  page.on('websocket', ws => {
    ws.on('framereceived', ({ payload }) => received.push(JSON.parse(payload)))
    ws.on('framesent', ({ payload }) => sent.push(JSON.parse(payload)))
  })
  const lcdShows = () => peer.read('lcd').match(/^LCD SHOW .*$/gm) ?? []
  const jobs = () => received.filter(message => ['ai.submitted', 'ai.status'].includes(message.type))
  const statuses = (source, id) => jobs().filter(message => message.type === 'ai.status' && message.source === source && message.id === id)
  const submit = page.getByRole('button', { name: 'Отправить тестовый AI-запрос' })
  try {
    await expect.poll(() => peer.read('lcd')).toMatch(/^LCD PAIR \d{6}$/m)
    const code = peer.read('lcd').match(/^LCD PAIR (\d{6})$/m)[1]
    await expect.poll(async () => {
      peer.check()
      try { return (await page.request.get(origin, { timeout: 500 })).status() } catch { return 0 }
    }).toBe(200)
    await page.goto(origin)
    await expect(page.getByText(code, { exact: true })).toBeVisible()
    await page.getByRole('button', { name: 'Подтвердить сопряжение' }).click()
    await expect(page.getByText('Подтверждение Studio: получено сервером', { exact: true })).toBeVisible()
    await expect(page.getByText('Ответ StickS3: получен', { exact: true })).toBeVisible()
    const input = page.getByLabel('Текст тестового AI-запроса')
    await input.fill('Не отправлять до Enter на CardKB2')
    await expect(submit).toBeDisabled()
    await expect(page.getByText('USB: Сопряжение', { exact: true })).toBeVisible()
    expect(peer.read('lcd')).not.toContain('LCD PAIR CLEAR')
    expect(peer.read('usb')).not.toMatch(/ 0 HELLO confirm\n/)
    peer.card('\n')
    await expect.poll(() => peer.read('lcd')).toContain('LCD PAIR CLEAR\n')
    await expect(page.getByText('USB: Сопряжён', { exact: true })).toBeVisible()
    await expect(page.getByText('Режим: LOCAL', { exact: true })).toBeVisible()

    peer.card('add 6 7\n')
    await expect.poll(() => peer.read('usb')).toMatch(/(?:^|\n)13\r\n> /)
    const cardText = 'Hello from CardKB2 host'
    peer.card(`/ai ${cardText}`)
    // The host terminal doesn't echo draft keys; observe a bounded quiet window.
    await delay(250)
    expect(peer.read('usb')).not.toContain(' AI_REQUEST ')
    expect(jobs()).toEqual([])
    expect(lcdShows()).toEqual([])
    peer.card('\n')
    await expect(page.getByText(cardText, { exact: true })).toBeVisible()
    await expect.poll(lcdShows).toEqual(['LCD SHOW S01 OK #1'])
    await expect.poll(() => statuses('cardkb2', 1).map(message => message.state)).toEqual(['accepted', 'done', 'shown'])
    const cardRequest = jobs().filter(message => message.type === 'ai.submitted')
    expect(cardRequest).toEqual([expect.objectContaining({ source: 'cardkb2', id: 1, text: cardText })])
    const { sid } = cardRequest[0]
    expect(peer.read('usb')).toContain(`\x02ROSP/1 ${sid} 1 AI_REQUEST ${cardText}\n`)
    expect(peer.read('usb')).toContain(`\x02ROSP/1 ${sid} 1 AI_STATUS shown\n`)
    await expect(page.locator('#task .result')).toHaveText('Показ подтверждён платой')

    const browserText = 'Проверка из Chromium'
    await input.fill(browserText)
    await submit.click()
    await expect.poll(lcdShows).toEqual(['LCD SHOW S01 OK #1', 'LCD SHOW S01 OK #2'])
    await expect.poll(() => statuses('browser', 2).map(message => message.state)).toEqual(['pending', 'accepted', 'done', 'shown'])
    const browserRequest = sent.filter(message => message.type === 'ai.request')
    expect(browserRequest).toEqual([expect.objectContaining({ sid, text: browserText })])
    expect(statuses('browser', 2).at(-1)).toMatchObject({ sid, client_id: browserRequest[0].client_id })
    expect(peer.read('usb')).toContain(`\x02ROSP/1 ${sid} 2 AI_STATUS shown\n`)
    await expect(page.locator('#task')).toContainText('Studio #2')
    await expect(page.locator('#task .result')).toHaveText('Показ подтверждён платой')
  } finally {
    await peer.stop()
  }
})
