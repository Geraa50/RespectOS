import { spawn } from 'node:child_process'
import { once } from 'node:events'
import { createInterface } from 'node:readline'
import { fileURLToPath } from 'node:url'
import { expect, test } from '@playwright/test'

const testUrl = 'http://127.0.0.1:18765/'

test('Chromium → FastAPI → PTY: заявки, ошибка CardKB2, ACK со счётчиками очистки и восстановление WS', async ({ page }) => {
  test.setTimeout(30000)
  const peer = spawn(process.env.STUDIO_PYTHON || 'python3', ['-B', fileURLToPath(new URL('./pty-peer.py', import.meta.url))], {
    stdio: ['pipe', 'pipe', 'inherit'],
  })
  const closed = once(peer, 'close')
  void closed.catch(() => {})
  const replies = createInterface({ input: peer.stdout })[Symbol.asyncIterator]()
  async function readReply() {
    const reply = await replies.next()
    if (reply.done) throw new Error('PTY завершился до ответа')
    const data = JSON.parse(reply.value)
    if (data.error) throw new Error(`PTY: ${data.error}`)
    return data.result
  }
  async function rpc(op, fields = {}) {
    peer.stdin.write(`${JSON.stringify({ op, ...fields })}\n`)
    return readReply()
  }
  const device = (id, kind, body, split) => rpc('send', { id, kind, body, split })
  try {
    expect(await readReply()).toBe(testUrl)
    const offer = await rpc('read')
    expect(offer).toEqual([expect.stringMatching(/^[a-f0-9]{16}$/), 0, 'HELLO', expect.stringMatching(/^offer \S+$/)])
    const [sid, , , offerBody] = offer
    await device(0, 'HELLO', 'ready')
    await device(0, 'HELLO', 'confirm')

    await page.addInitScript(() => {
      window.WebSocket = class extends window.WebSocket {
        constructor(url) {
          super(url)
          window.testStudioSocket = this
        }
        send(data) {
          super.send(data)
          if (JSON.parse(data).type === 'ai.request') window.testStudioRequest = data
        }
      }
    })
    const connections = []
    const outgoing = []
    page.on('websocket', ws => {
      const received = []
      connections.push(received)
      ws.on('framereceived', ({ payload }) => received.push(JSON.parse(payload)))
      ws.on('framesent', ({ payload }) => outgoing.push(JSON.parse(payload)))
    })
    await page.goto(testUrl)
    await expect(page.getByText(offerBody.split(' ')[1], { exact: true })).toBeVisible()
    const diagnostics = page.getByRole('region', { name: 'Диагностика CardKB2' })
    const probe = diagnostics.getByRole('button', { name: 'Проверить CardKB2' })
    const probeStatus = diagnostics.getByRole('status')
    const probes = () => outgoing.filter(message => message.type === 'cardkb2.probe')
    await expect(probe).toBeDisabled()
    await page.getByRole('button', { name: 'Подтвердить сопряжение' }).click()
    expect(await rpc('read')).toEqual([sid, 0, 'HELLO', 'paired'])
    await device(0, 'HELLO', 'paired')
    await device(0, 'HELLO', 'mode LOCAL')
    await expect(page.getByText('Режим: LOCAL', { exact: true })).toBeVisible()

    const cardText = 'Проверка UTF-8 по частям — CardKB2'
    const result = page.locator('#task .result')
    await device(1, 'AI_REQUEST', cardText, true)
    expect(await rpc('read')).toEqual([sid, 1, 'AI_STATUS', 'accepted'])
    expect(await rpc('read')).toEqual([sid, 1, 'AI_STATUS', 'done S01 OK #1'])
    await expect(page.getByText(cardText, { exact: true })).toBeVisible()
    await expect(result).toHaveText('Ответ готов')
    await expect(probe).toBeDisabled()
    await device(1, 'AI_STATUS', 'shown')
    await expect(result).toHaveText('Показ подтверждён платой')

    await expect(probe).toBeEnabled()
    expect(await rpc('quiet')).toBeNull()
    expect(probes()).toHaveLength(0)
    const check = async state => {
      const [byte] = await Promise.all([rpc('probe', { state }), probe.click()])
      expect(byte).toBe('1e')
    }
    const request = { v: 1, type: 'cardkb2.probe', sid }
    await check('error')
    await expect(probeStatus).toContainText('Ошибка чтения.')
    await expect(probeStatus).toContainText('Первая ошибка серии: нет ACK на адрес 0x5F.')
    await expect(probeStatus).toContainText('Последняя ошибка серии: ошибка при формировании STOP.')
    await expect(probeStatus).toContainText('Смена задачи при первом чтении: да.')
    await expect(probeStatus).toContainText('Эти наблюдения не устанавливают причину сбоя.')
    expect(connections[0]).toContainEqual({
      v: 1, type: 'cardkb2.result', sid, state: 'error', detail: { first: 'nack', last: 'stop', preempted: true },
    })
    expect(probes()).toEqual([request])

    // The bridge rate-limits probes to one per second. Also check for unsolicited PTY traffic.
    expect(await rpc('quiet', { timeout: 1 })).toBeNull()
    await check('ack_clear')
    await expect(probeStatus).toContainText('ACK — чтение прошло успешно.')
    await expect(probeStatus.locator('time')).toHaveText(/^\d{2}:\d{2}:\d{2}$/)
    await expect(probeStatus.getByRole('list')).toHaveCount(0)
    await expect(probeStatus).not.toContainText('Эти наблюдения не устанавливают причину сбоя.')
    await expect(probeStatus).toContainText('С запуска из RAM: попыток очистки шины — 2, из них с успешным следующим чтением — 1.')
    await expect(probeStatus).toContainText('Это не подтверждает доставку символа и не устанавливает причину сбоя.')
    expect(probes()).toEqual([request, request])
    expect(connections[0]).toContainEqual({
      v: 1, type: 'cardkb2.result', sid, state: 'ack', recovery: { attempts: 2, verified: 1 },
    })

    expect(await rpc('quiet', { timeout: 1 })).toBeNull()
    await check('ack')
    await expect.poll(() => connections[0]).toContainEqual({ v: 1, type: 'cardkb2.result', sid, state: 'ack' })
    await expect(probeStatus).toContainText('ACK — чтение прошло успешно.')
    await expect(probeStatus).not.toContainText('попыток очистки шины')
    expect(probes()).toEqual([request, request, request])
    await expect(page.getByRole('list', { name: 'История запросов' }).getByRole('listitem')).toHaveCount(1)
    await expect(result).toHaveText('Показ подтверждён платой')

    await page.getByLabel('Текст тестового AI-запроса').fill('Из браузера')
    await page.getByRole('button', { name: 'Отправить тестовый AI-запрос' }).click()
    expect(await rpc('read')).toEqual([sid, 2, 'AI_REQUEST', 'Из браузера'])
    await page.evaluate(() => window.testStudioSocket.close())
    await expect(page.getByText('WS: Нет связи · повтор', { exact: true })).toBeVisible()
    await device(2, 'AI_STATUS', 'accepted')
    expect(await rpc('read')).toEqual([sid, 2, 'AI_STATUS', 'done S01 OK #2'])
    await device(2, 'AI_STATUS', 'shown')
    await expect(page.getByText('USB: Сопряжён', { exact: true })).toBeVisible()
    await expect(result).toHaveText('Показ подтверждён платой')
    await expect(probeStatus).toBeEmpty()
    await expect(probe).toBeEnabled()
    expect(probes()).toEqual([request, request, request])
    const browserRequests = () => outgoing.filter(message => message.type === 'ai.request')
    expect(browserRequests()).toHaveLength(1)
    expect(connections).toHaveLength(2)
    expect(connections[1][0]).toMatchObject({ type: 'snapshot', sid, statuses: expect.arrayContaining([
      expect.objectContaining({ id: 2, state: 'shown', client_id: browserRequests()[0].client_id }),
    ]) })
    expect(await rpc('quiet')).toBeNull()
    await page.evaluate(() => window.testStudioSocket.send(window.testStudioRequest))
    expect(await rpc('quiet')).toBeNull()
    await expect(result).toHaveText('Показ подтверждён платой')
  } finally {
    peer.stdin.end()
    await closed
  }
})
