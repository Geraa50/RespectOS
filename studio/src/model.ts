import type { Cardkb2Outcome, Incoming, RequestState, Snapshot, Status } from './protocol.ts'

export type Row = {
  sid: string; id?: number; clientId?: string; source: Status['source']; text?: string;
  state: RequestState | 'unconfirmed'; at: string; error?: string;
}
type Log = { at: string; label: string }
type Probe = { state: 'waiting'; deadline: number }
  | { state: 'timeout' | 'send_failed'; at: string }
  | (Cardkb2Outcome & { at: string })
export type Model = {
  ws: 'connecting' | 'open' | 'closed'; snapshot: Snapshot | null; fresh: boolean;
  rows: Row[]; logs: Log[]; pairSent: boolean; pairDeadline?: number; globalError?: string;
  probe?: Probe;
}
type Action = (
  { type: 'ws'; state: Model['ws'] } | { type: 'incoming'; message: Incoming; receivedAt: number }
  | { type: 'request'; sid: string; clientId: string; text: string }
  | { type: 'probe.sent'; sid: string; deadline: number } | { type: 'probe.failed'; sid: string }
  | { type: 'probe.timeout'; deadline: number }
  | { type: 'pair' } | { type: 'invalid' }
) & { at: string }

export const initialModel: Model = { ws: 'connecting', snapshot: null, fresh: false, rows: [], logs: [], pairSent: false }
export const labels: Record<Row['state'], string> = {
  pending: 'Ожидание', accepted: 'Принят', done: 'Ответ готов', shown: 'Показ подтверждён платой',
  unknown: 'Исход неизвестен', error: 'Ошибка', unconfirmed: 'Сервер не подтвердил приём',
}
export const usbLabels = { disconnected: 'Отключён', pairing: 'Сопряжение', paired: 'Сопряжён' } as const
export const wsLabels = { connecting: 'Подключение', open: 'Подключён', closed: 'Нет связи · повтор' } as const
export const CARDKB2_TIMEOUT_MS = 3000

const activeRequest = (state: Row['state']) => state === 'pending' || state === 'accepted' || state === 'done'

export function probeSid(model: Model) {
  const { ws, fresh, snapshot, probe, rows } = model
  if (ws !== 'open' || !fresh || snapshot?.cardkb2_probe !== true || snapshot.usb !== 'paired' || !snapshot.sid) return
  // The wire reply has no request ID; a late reply must not match a new click.
  if (probe?.state === 'waiting' || probe?.state === 'timeout') return
  if (!rows.some(row => row.sid === snapshot.sid && activeRequest(row.state))) return snapshot.sid
}

export function pairOffer(model: Model) {
  const { ws, fresh, snapshot } = model
  if (ws === 'open' && fresh && snapshot?.usb === 'pairing' && snapshot.sid && snapshot.code) {
    return { sid: snapshot.sid, code: snapshot.code, pairing: snapshot.pairing }
  }
}

export function pairSeconds(model: Model, clock: number) {
  const pairing = pairOffer(model)?.pairing
  if (!pairing || model.pairDeadline === undefined) return undefined
  return Math.ceil(Math.max(0, Math.min(pairing.remaining_ms, model.pairDeadline - clock)) / 1000)
}

export function rowKey(row: Row) {
  return `${row.sid}:${row.clientId ?? row.id}`
}

function updateRows(rows: Row[], patch: Row): Row[] {
  const index = rows.findIndex(row => rowKey(row) === rowKey(patch))
  if (index < 0) return [...rows, patch].slice(-256)
  return rows.map((row, i) => i === index ? { ...row, ...patch } : row)
}

function statusRow(status: Status, at: string): Row {
  return { sid: status.sid, id: status.id, clientId: status.client_id, source: status.source, state: status.state, at, error: undefined }
}

export function reduce(model: Model, action: Action): Model {
  const { at } = action
  function log(label: string, patch: Partial<Model> = {}): Model {
    return { ...model, ...patch, logs: [...model.logs, { at, label }].slice(-100) }
  }
  switch (action.type) {
    case 'ws':
      return model.ws === action.state ? model : log(`WS: ${wsLabels[action.state]}`, { ws: action.state, fresh: false, pairSent: false, pairDeadline: undefined, probe: undefined })
    case 'probe.sent':
      return probeSid(model) === action.sid ? { ...model, probe: { state: 'waiting', deadline: action.deadline } } : model
    case 'probe.failed':
      return probeSid(model) === action.sid ? { ...model, probe: { state: 'send_failed', at } } : model
    case 'probe.timeout':
      return model.probe?.state === 'waiting' && model.probe.deadline === action.deadline
        ? { ...model, probe: { state: 'timeout', at } } : model
    case 'pair':
      return log('Отправлено подтверждение Studio; ожидается подтверждение сервера.', { pairSent: true, globalError: undefined })
    case 'request':
      return log('Studio: отправлена тестовая заявка.', {
        rows: updateRows(model.rows, { sid: action.sid, clientId: action.clientId, text: action.text, at, state: 'pending', source: 'browser' }), globalError: undefined,
      })
    case 'invalid':
      return log('WS: неподдерживаемое сообщение проигнорировано.')
  }
  const event = action.message
  if (event.type === 'snapshot') {
    const sameSid = model.snapshot?.sid === event.sid
    const statuses = event.statuses.filter(status => status.sid === event.sid)
    const reported = new Set(statuses.map(status => rowKey(statusRow(status, at))))
    const rows = model.rows.map((row): Row => {
      if (!sameSid && row.sid === model.snapshot?.sid && !reported.has(rowKey(row))) {
        if (row.state === 'pending' && row.id === undefined) return { ...row, state: 'unconfirmed', at }
        if (activeRequest(row.state)) return { ...row, state: 'unknown', at }
      }
      if (!model.fresh && row.sid === event.sid && row.state === 'pending' && row.id === undefined && !reported.has(rowKey(row))) {
        return { ...row, state: 'unconfirmed', at }
      }
      return row
    })
    return log(`Снимок: USB — ${usbLabels[event.usb]} · режим ${event.mode ?? 'неизвестен'}`, {
      snapshot: event, fresh: true, rows: statuses.reduce((acc, status) => updateRows(acc, statusRow(status, at)), rows),
      probe: sameSid && event.usb === 'paired' && event.cardkb2_probe === true ? model.probe : undefined,
      pairSent: model.pairSent && sameSid && event.usb === 'pairing' && model.snapshot?.code === event.code && !event.pairing?.user_confirm,
      pairDeadline: event.pairing ? action.receivedAt + event.pairing.remaining_ms : undefined,
      globalError: model.fresh ? model.globalError : undefined,
    })
  }
  if (event.type === 'error') {
    const row = model.rows.find(r => r.sid === model.snapshot?.sid && r.clientId === event.client_id && event.client_id !== undefined)
    return log(`Ошибка WS-протокола: ${event.code}`, row
      ? { rows: updateRows(model.rows, { ...row, at, state: 'error', error: event.code }) }
      : { globalError: event.code, pairSent: event.client_id ? model.pairSent : false })
  }
  if (!model.fresh || event.sid !== model.snapshot?.sid) return model
  if (event.type === 'cardkb2.result') {
    if (model.probe?.state !== 'waiting') return model
    if (action.receivedAt >= model.probe.deadline) return { ...model, probe: { state: 'timeout', at } }
    if (event.state === 'error' && event.detail) {
      const { detail, recovery } = event
      return { ...model, probe: { state: 'error', detail, at, ...(recovery && { recovery }) } }
    }
    if (event.state === 'ack') {
      const { recovery } = event
      return { ...model, probe: { state: 'ack', at, ...(recovery && { recovery }) } }
    }
    return { ...model, probe: { state: event.state, at } }
  }
  if (event.type === 'ai.submitted') {
    const prior = model.rows.find(row => row.sid === event.sid && row.id === event.id)
    return log(`CardKB2 #${event.id}: текст отправлен.`, {
      rows: updateRows(model.rows, prior ? { ...prior, text: event.text } : {
        sid: event.sid, id: event.id, text: event.text, source: 'cardkb2', state: 'pending', at,
      }),
    })
  }
  return log(`${event.source === 'browser' ? 'Studio' : 'CardKB2'} #${event.id}: ${labels[event.state]} · stub`, {
    rows: updateRows(model.rows, statusRow(event, at)),
  })
}
