import assert from 'node:assert/strict'
import { test } from 'node:test'
import { CARDKB2_TIMEOUT_MS, initialModel, pairOffer, pairSeconds, probeSid, reduce } from '../src/model.ts'
import type { Model } from '../src/model.ts'
import { byteLength, CARDKB2_STATES, parseIncoming, textError, wsUrl } from '../src/protocol.ts'
import type { Incoming, Snapshot, Status } from '../src/protocol.ts'

const sid = '0123456789abcdef'
const clientId = '6bab956b-0be8-4353-94fc-6ea66a780f34'
const at = '00:00:00'
const snapshot: Snapshot = { v: 1, type: 'snapshot', sid, usb: 'paired', mode: 'LOCAL', statuses: [] }
const status: Status = { v: 1, type: 'ai.status', sid, id: 2, client_id: clientId, source: 'browser', state: 'shown', backend: 'stub' }
const incoming = (model: Model, message: Incoming, receivedAt = 100) => reduce(model, { at, type: 'incoming', message, receivedAt })
const opened = reduce(initialModel, { at, type: 'ws', state: 'open' })
const pending = () => reduce(incoming(opened, snapshot), { at, type: 'request', sid, clientId, text: 'Привет' })
const legacyOffer = { ...snapshot, usb: 'pairing', code: '000097' } as const
const offer = { ...legacyOffer, pairing: { ready: false, device_confirm: false, user_confirm: false, remaining_ms: 60_000 } }

test('лимит учитывает UTF-8; управляющие символы, пустая строка и битые суррогаты не проходят', () => {
  assert.equal(byteLength('я'.repeat(60)), 120)
  assert.equal(textError('я'.repeat(60)), null)
  assert.equal(textError('🙂'.repeat(30)), null)
  for (const bad of ['я'.repeat(61), '  ', 'a\nb', 'a\u0002b', 'a\u0085b', '\ud800']) assert.ok(textError(bad))
})

test('ROSP/1 валидирует оболочку, состояния и поля корреляции', () => {
  assert.deepEqual(parseIncoming(JSON.stringify({ ...snapshot, statuses: [status] })), { ...snapshot, statuses: [status] })
  assert.deepEqual(parseIncoming(JSON.stringify({ ...snapshot, usb: 'pairing', code: '0421' })), { ...snapshot, usb: 'pairing', code: '0421' })
  assert.ok(parseIncoming(JSON.stringify({ ...status, state: 'unknown' })))
  for (const invalid of [{ ...snapshot, v: 2 }, { ...snapshot, sid: null }, { ...snapshot, statuses: [{ ...status, state: 'success' }] },
    { ...status, id: 1 }, { ...status, id: 4294967296 }, { ...status, backend: 'gpt' }, { ...status, client_id: undefined },
    { ...status, type: 'usb.raw' }, { v: 1, type: 'error', code: '<текст>' }]) assert.equal(parseIncoming(JSON.stringify(invalid)), null)
  assert.equal(parseIncoming('not json'), null)
  assert.equal(wsUrl({ protocol: 'http:', host: '127.0.0.1:8765' }), 'ws://127.0.0.1:8765/studio/ws')
  assert.equal(wsUrl({ protocol: 'https:', host: 'localhost:8765' }), 'wss://localhost:8765/studio/ws')
})

test('снимок после разрыва восстанавливает заявку по client_id без нового ID и без тела на сервере', () => {
  const closed = reduce(pending(), { at, type: 'ws', state: 'closed' })
  assert.equal(closed.fresh, false)
  const result = incoming(reduce(closed, { at, type: 'ws', state: 'open' }), { ...snapshot, statuses: [status] })
  assert.equal(result.rows.length, 1)
  assert.equal(result.rows[0].id, 2)
  assert.equal(result.rows[0].state, 'shown')
  assert.equal(result.rows[0].text, 'Привет')
  assert.ok(result.logs.every(log => !log.label.includes('Привет')))
})

test('пропуск заявки в снимке на той же связи не означает отказ; после реконнекта — приём не подтверждён', () => {
  assert.equal(incoming(pending(), snapshot).rows[0].state, 'pending')
  const closed = reduce(pending(), { at, type: 'ws', state: 'closed' })
  assert.equal(incoming(reduce(closed, { at, type: 'ws', state: 'open' }), snapshot).rows[0].state, 'unconfirmed')
})

test('ошибка сопоставляется по client_id, чужой sid не меняет текущий сеанс', () => {
  const model = pending()
  assert.equal(incoming(model, { ...status, sid: 'ffffffffffffffff' }), model)
  const failed = incoming(model, { v: 1, type: 'error', code: 'BUSY', client_id: clientId })
  assert.equal(failed.rows[0].state, 'error')
  assert.equal(failed.rows[0].error, 'BUSY')
  assert.equal(failed.globalError, undefined)
  const replaced = incoming(incoming(model, { ...status, state: 'done' }), { ...snapshot, sid: 'ffffffffffffffff' })
  assert.equal(replaced.rows[0].state, 'unknown')
})

test('подтверждение Studio не означает сопряжение; код не попадает в журнал', () => {
  const pairing = { ...snapshot, usb: 'pairing', code: '0097' } as const
  const sent = reduce(incoming(opened, pairing), { at, type: 'pair' })
  assert.equal(sent.snapshot?.usb, 'pairing')
  assert.equal(incoming(sent, pairing).pairSent, true)
  assert.equal(incoming(sent, { ...pairing, code: '0036' }).pairSent, false)
  assert.equal(incoming(sent, snapshot).pairSent, false)
  assert.ok(sent.logs.every(log => !log.label.includes('0097')))
})

test('pairing необязателен и валидируется только вместе с предложением кода', () => {
  assert.deepEqual(parseIncoming(JSON.stringify(legacyOffer)), legacyOffer)
  const expiring = { ...offer, pairing: { ...offer.pairing, ready: true, remaining_ms: 0 } }
  assert.deepEqual(parseIncoming(JSON.stringify(expiring)), expiring)
  const malformed = [null, [], {}, { ...offer.pairing, ready: 1 }, { ...offer.pairing, device_confirm: 'false' },
    { ...offer.pairing, user_confirm: undefined }, ...[-1, 0.5, '1000', Number.MAX_SAFE_INTEGER + 1].map(remaining_ms => ({ ...offer.pairing, remaining_ms }))]
  for (const pairing of malformed) assert.equal(parseIncoming(JSON.stringify({ ...offer, pairing })), null)
  assert.equal(parseIncoming(JSON.stringify({ ...offer, code: undefined })), null)
  assert.equal(parseIncoming(JSON.stringify({ ...offer, usb: 'paired' })), null)
})

test('подтверждения берутся из текущего снимка; отправка Studio не считается получением', () => {
  const waiting = incoming(opened, offer)
  const sent = reduce(waiting, { at, type: 'pair' })
  assert.equal(sent.pairSent, true)
  assert.deepEqual(pairOffer(sent)?.pairing, offer.pairing)
  const ready = incoming(sent, { ...offer, pairing: { ...offer.pairing, ready: true } })
  assert.equal(ready.pairSent, true)
  assert.deepEqual(pairOffer(ready)?.pairing, { ...offer.pairing, ready: true })
  const confirmed = incoming(ready, { ...offer, pairing: { ...offer.pairing, ready: true, user_confirm: true } })
  assert.equal(confirmed.pairSent, false)
  assert.equal(pairOffer(confirmed)?.pairing?.user_confirm, true)
  assert.equal(pairOffer(confirmed)?.pairing?.device_confirm, false)
  const both = incoming(confirmed, { ...offer, pairing: { ...offer.pairing, ready: true, device_confirm: true, user_confirm: true } })
  const newSid = 'ffffffffffffffff'
  const rotated = incoming(both, { ...offer, sid: newSid })
  assert.deepEqual(pairOffer(rotated), { sid: newSid, code: offer.code, pairing: offer.pairing })
  assert.equal(incoming(sent, { ...offer, sid: newSid }).pairSent, false)
  const legacy = incoming(both, { ...legacyOffer, sid: newSid })
  assert.equal(pairOffer(legacy)?.pairing, undefined)
  assert.equal(pairSeconds(legacy, 100), undefined)
  assert.equal(pairOffer(reduce(both, { at, type: 'ws', state: 'closed' })), undefined)
  assert.equal(pairOffer(incoming(both, snapshot)), undefined)
})

test('отсчёт привязан к остатку из последнего снимка и не уходит ниже нуля', () => {
  const start = incoming(opened, offer, 100)
  assert.equal(pairSeconds(start, 0), 60)
  assert.equal(pairSeconds(start, 1100), 59)
  const update = incoming(start, { ...offer, pairing: { ...offer.pairing, remaining_ms: 2500 } }, 58_000)
  assert.equal(pairSeconds(update, 58_000), 3)
  assert.equal(pairSeconds(update, 58_500), 2)
  assert.equal(pairSeconds(update, 60_499), 1)
  assert.equal(pairSeconds(update, 60_500), 0)
  assert.equal(pairSeconds(update, 62_000), 0)
  assert.equal(pairSeconds(incoming(update, { ...offer, sid: 'ffffffffffffffff' }, 62_000), 62_000), 60)
  assert.equal(pairSeconds(reduce(update, { at, type: 'ws', state: 'closed' }), 59_000), undefined)
})

const probeSnapshot = { ...snapshot, cardkb2_probe: true } as const
const probeReady = incoming(opened, probeSnapshot)
const deadline = 100 + CARDKB2_TIMEOUT_MS
const sent = { type: 'probe.sent', sid, deadline, at } as const
const reply = { v: 1, type: 'cardkb2.result', sid, state: 'ack' } as const
const detailedError = { ...reply, state: 'error', detail: { first: 'nack', last: 'stop', preempted: true } } as const
const recovery = { attempts: 2, verified: 1 }

test('CardKB2: опциональный флаг и отдельный набор результатов', () => {
  for (const message of [snapshot, probeSnapshot, ...CARDKB2_STATES.map(state => ({ ...reply, state }))]) {
    assert.deepEqual(parseIncoming(JSON.stringify(message)), message)
  }
  for (const message of [{ ...snapshot, cardkb2_probe: 'true' }, { ...reply, v: 2 }, { ...reply, sid: null },
    { ...reply, sid: 'bad' }, { ...reply, state: 'shown' }, { ...reply, state: 'timeout' }]) {
    assert.equal(parseIncoming(JSON.stringify(message)), null)
  }
})

test('CardKB2: detail только у ошибки, с известными кодами и булевым признаком смены задачи', () => {
  const { detail } = detailedError
  for (const code of ['init', 'scl', 'sda', 'nack', 'release', 'stop']) {
    for (const candidate of [{ ...detail, first: code }, { ...detail, last: code, preempted: false }]) {
      const message = { ...detailedError, detail: candidate }
      assert.deepEqual(parseIncoming(JSON.stringify(message)), message)
    }
  }
  for (const candidate of [null, [], 'nack', {}, { ...detail, first: undefined }, { ...detail, last: undefined },
    { ...detail, preempted: undefined }, { ...detail, first: 'NACK' }, { ...detail, last: 'unknown' },
    { ...detail, first: 1 }, { ...detail, last: null }, { ...detail, preempted: 1 }, { ...detail, preempted: 'false' }]) {
    assert.equal(parseIncoming(JSON.stringify({ ...detailedError, detail: candidate })), null)
  }
  for (const state of CARDKB2_STATES.filter(state => state !== 'error')) {
    assert.equal(parseIncoming(JSON.stringify({ ...detailedError, state })), null)
  }
})

test('CardKB2: recovery только у ACK и ошибки с detail; счётчики в допустимых пределах uint32', () => {
  for (const result of [reply, detailedError]) {
    for (const counts of [recovery, { attempts: 1, verified: 0 }, { attempts: 0xffffffff, verified: 0xffffffff }]) {
      const message = { ...result, recovery: counts }
      assert.deepEqual(parseIncoming(JSON.stringify(message)), message)
    }
  }
  for (const state of CARDKB2_STATES.filter(state => state !== 'ack')) {
    assert.equal(parseIncoming(JSON.stringify({ ...reply, state, recovery })), null)
  }
  assert.equal(parseIncoming(JSON.stringify({ ...detailedError, detail: null, recovery })), null)

  for (const counts of [null, [], {}, 1, { attempts: 2 }, { verified: 1 },
    ...[0, -1, 1.5, '2', true, null, 0x100000000].map(attempts => ({ ...recovery, attempts })),
    ...[-1, 0.5, '1', false, null, 3].map(verified => ({ ...recovery, verified })),
    { attempts: 0xffffffff, verified: 0x100000000 }]) {
    assert.equal(parseIncoming(JSON.stringify({ ...reply, recovery: counts })), null, JSON.stringify(counts))
  }
})

test('CardKB2: нужен свежий сопряжённый сеанс без активной заявки и другой проверки', () => {
  assert.equal(probeSid(probeReady), sid)
  const active = ['pending', 'accepted', 'done'] as const
  for (const model of [opened, incoming(opened, snapshot), incoming(opened, { ...offer, cardkb2_probe: true }),
    reduce(probeReady, { type: 'ws', state: 'closed', at }), incoming(opened, { ...probeSnapshot, usb: 'disconnected' }),
    incoming(pending(), probeSnapshot), reduce(probeReady, sent),
    ...active.map(state => incoming(opened, { ...probeSnapshot, statuses: [{ ...status, state }] }))]) {
    assert.equal(probeSid(model), undefined)
    assert.equal(reduce(model, sent), model)
  }
  assert.equal(probeSid(incoming(opened, { ...probeSnapshot, statuses: [status] })), sid)
  assert.equal(probeSid(incoming(opened, { ...probeSnapshot, statuses: [{ ...status, state: 'done', sid: 'ffffffffffffffff' }] })), sid)
})

test('CardKB2: только ожидаемый ответ текущего sid; время отдельно от заявок AI', () => {
  assert.equal(incoming(probeReady, reply), probeReady)
  const waiting = reduce(probeReady, sent)
  assert.equal(incoming(waiting, { ...reply, sid: 'ffffffffffffffff' }), waiting)
  for (const state of CARDKB2_STATES) {
    const message = parseIncoming(JSON.stringify({ ...reply, state }))
    assert.ok(message)
    const result = reduce(waiting, { type: 'incoming', message, receivedAt: deadline - 1, at: '00:00:01' })
    assert.deepEqual(result.probe, { state, at: '00:00:01' })
    assert.equal(result.rows, waiting.rows)
    assert.equal(result.logs, waiting.logs)
    assert.equal(probeSid(result), sid)
  }
  const failed = reduce(probeReady, { type: 'probe.failed', sid, at })
  assert.deepEqual(failed.probe, { state: 'send_failed', at })
  assert.equal(probeSid(failed), sid)
})

test('CardKB2: таймаут не трактуется как ошибка чтения; поздний ответ игнорируется', () => {
  const waiting = reduce(probeReady, sent)
  const timeout = { type: 'probe.timeout', deadline, at } as const
  const expired = reduce(waiting, timeout)
  assert.deepEqual(expired.probe, { state: 'timeout', at })
  assert.deepEqual(incoming(waiting, reply, deadline), expired)
  assert.deepEqual(incoming(waiting, detailedError, deadline), expired)
  assert.equal(probeSid(expired), undefined)
  assert.equal(incoming(expired, reply, deadline + 1), expired)
  assert.equal(reduce(waiting, { ...timeout, deadline: deadline - 1 }), waiting)
  const complete = incoming(waiting, reply)
  assert.equal(reduce(complete, timeout), complete)
})

test('CardKB2: детали относятся только к ожидаемой проверке и не переносятся в следующий результат', () => {
  assert.equal(incoming(probeReady, detailedError), probeReady)
  const waiting = reduce(probeReady, sent)
  assert.equal(incoming(waiting, { ...detailedError, sid: 'ffffffffffffffff' }), waiting)
  const complete = incoming(waiting, detailedError)
  assert.deepEqual(complete.probe, { state: 'error', detail: detailedError.detail, at })
  assert.equal(incoming(complete, probeSnapshot).probe, complete.probe)
  const next = reduce(complete, sent)
  assert.deepEqual(next.probe, { state: 'waiting', deadline })
  assert.deepEqual(incoming(next, reply).probe, { state: 'ack', at })
  assert.deepEqual(incoming(next, { ...reply, state: 'error' }).probe, { state: 'error', at })
})

test('CardKB2: счётчики сохраняются у текущего результата, но не у следующего старого ответа или таймаута', () => {
  const waiting = reduce(probeReady, sent)
  const ack = { ...reply, recovery }
  const error = { ...detailedError, recovery }
  assert.deepEqual(incoming(waiting, ack, deadline).probe, { state: 'timeout', at })
  const failed = incoming(waiting, error)
  assert.deepEqual(failed.probe, { state: 'error', detail: error.detail, recovery, at })
  const checked = incoming(reduce(failed, sent), ack)
  assert.deepEqual(checked.probe, { state: 'ack', recovery, at })
  assert.deepEqual(incoming(reduce(checked, sent), reply).probe, { state: 'ack', at })
  assert.deepEqual(incoming(reduce(failed, sent), detailedError).probe, { state: 'error', detail: error.detail, at })
  assert.deepEqual(incoming(reduce(failed, sent), { ...reply, state: 'error' }).probe, { state: 'error', at })
})

test('CardKB2: обрыв, смена sid и утрата сопряжения очищают ожидание и результат', () => {
  const waiting = reduce(probeReady, sent)
  const complete = incoming(waiting, reply)
  assert.equal(incoming(complete, probeSnapshot).probe, complete.probe)
  for (const model of [waiting, complete, incoming(waiting, detailedError), incoming(waiting, reply, deadline)]) {
    const closed = reduce(model, { at, type: 'ws', state: 'closed' })
    assert.equal(closed.probe, undefined)
    const reconnected = incoming(reduce(closed, { at, type: 'ws', state: 'open' }), probeSnapshot)
    assert.equal(probeSid(reconnected), sid)
    assert.equal(incoming(reconnected, reply), reconnected)
    for (const next of [snapshot, { ...probeSnapshot, usb: 'disconnected' } as const, { ...probeSnapshot, sid: 'ffffffffffffffff' }]) {
      const changed = incoming(model, next)
      assert.equal(changed.probe, undefined)
      assert.equal(incoming(changed, reply), changed)
    }
  }
})
