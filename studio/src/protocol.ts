export const MAX_BYTES = 120
export const STATES = ['pending', 'accepted', 'done', 'shown', 'unknown', 'error'] as const
export type RequestState = typeof STATES[number]
export const CARDKB2_STATES = ['ack', 'error', 'not_polled', 'unknown', 'busy', 'not_paired'] as const
export type Cardkb2State = typeof CARDKB2_STATES[number]
const CARDKB2_ERRORS = ['init', 'scl', 'sda', 'nack', 'release', 'stop'] as const
export type Cardkb2Error = typeof CARDKB2_ERRORS[number]
type Cardkb2Detail = { first: Cardkb2Error; last: Cardkb2Error; preempted: boolean }
type Cardkb2Recovery = { attempts: number; verified: number }
export type Cardkb2Outcome = { state: 'error'; detail: Cardkb2Detail; recovery?: Cardkb2Recovery }
  | { state: 'ack'; detail?: never; recovery?: Cardkb2Recovery }
  | { state: Exclude<Cardkb2State, 'ack'>; detail?: never; recovery?: never }
type Source = 'browser' | 'cardkb2'
type Envelope = { v: 1 }
export type Status = Envelope & {
  type: 'ai.status'; sid: string; id: number; source: Source;
  client_id?: string; state: RequestState; backend: 'stub';
}
type Submitted = Envelope & {
  type: 'ai.submitted'; sid: string; id: number; source: 'cardkb2'; text: string;
}
type Pairing = { ready: boolean; device_confirm: boolean; user_confirm: boolean; remaining_ms: number }
export type Snapshot = Envelope & {
  type: 'snapshot'; sid: string | null; usb: 'disconnected' | 'pairing' | 'paired';
  code?: string; pairing?: Pairing; mode: 'LOCAL' | 'AI' | null; statuses: Status[]; cardkb2_probe?: true;
}
type Cardkb2Result = Envelope & { type: 'cardkb2.result'; sid: string } & Cardkb2Outcome
export type ServerError = Envelope & { type: 'error'; code: string; client_id?: string }
export type Incoming = Snapshot | Status | Submitted | ServerError | Cardkb2Result
export type Outgoing = Envelope & (
  { type: 'pair.confirm'; sid: string } |
  { type: 'cardkb2.probe'; sid: string } |
  { type: 'ai.request'; sid: string; client_id: string; text: string }
)

const sid = (v: unknown): v is string => typeof v === 'string' && /^[a-f0-9]{16}$/.test(v)
const uuid = (v: unknown): v is string => typeof v === 'string' && /^[a-f0-9]{8}(?:-[a-f0-9]{4}){3}-[a-f0-9]{12}$/i.test(v)
const record = (v: unknown): v is Record<string, unknown> => typeof v === 'object' && v !== null && !Array.isArray(v)
const uint32 = (v: unknown): v is number => typeof v === 'number' && Number.isInteger(v) && v >= 0 && v <= 0xffffffff
const id = (v: unknown, parity: number): v is number => uint32(v) && v > 0 && v % 2 === parity
const invalidChar = /[\u0000-\u001f\u007f-\u009f\ud800-\udfff]/u
export const byteLength = (text: string) => new TextEncoder().encode(text).length
export function textError(text: string): string | null {
  if (invalidChar.test(text)) return 'Нужна одна строка без управляющих символов.'
  if (!text.trim()) return 'Введите текст запроса.'
  if (byteLength(text) > MAX_BYTES) return 'Лимит ROSP/1 — 120 байт UTF-8.'
  return null
}

function isStatus(v: unknown): v is Status {
  return record(v) && v.v === 1 && v.type === 'ai.status' && sid(v.sid) && v.backend === 'stub'
    && STATES.some(state => state === v.state)
    && ((v.source === 'browser' && id(v.id, 0) && uuid(v.client_id))
      || (v.source === 'cardkb2' && id(v.id, 1) && v.client_id === undefined))
}

function isPairing(v: unknown): v is Pairing {
  return record(v) && typeof v.ready === 'boolean' && typeof v.device_confirm === 'boolean'
    && typeof v.user_confirm === 'boolean' && typeof v.remaining_ms === 'number'
    && Number.isSafeInteger(v.remaining_ms) && v.remaining_ms >= 0
}

function isCardkb2Detail(v: unknown): v is Cardkb2Detail {
  return record(v) && typeof v.preempted === 'boolean'
    && CARDKB2_ERRORS.some(code => code === v.first)
    && CARDKB2_ERRORS.some(code => code === v.last)
}

function isCardkb2Recovery(v: unknown): v is Cardkb2Recovery {
  return record(v) && uint32(v.attempts) && v.attempts >= 1 && uint32(v.verified) && v.verified <= v.attempts
}

export function parseIncoming(raw: unknown): Incoming | null {
  if (typeof raw !== 'string') return null
  let v: unknown
  try { v = JSON.parse(raw) } catch { return null }
  if (!record(v) || v.v !== 1) return null
  if (isStatus(v)) return v
  if (v.type === 'snapshot' && (v.sid === null || sid(v.sid))
    && (v.usb === 'disconnected' || ((v.usb === 'pairing' || v.usb === 'paired') && sid(v.sid)))
    && (v.mode === null || v.mode === 'LOCAL' || v.mode === 'AI')
    && (v.code === undefined || (typeof v.code === 'string' && v.code.length <= 120 && !textError(v.code)))
    && (v.pairing === undefined || (v.usb === 'pairing' && typeof v.code === 'string' && isPairing(v.pairing)))
    && (v.cardkb2_probe === undefined || v.cardkb2_probe === true)
    && Array.isArray(v.statuses) && v.statuses.every(isStatus)) return v as Snapshot
  if (v.type === 'cardkb2.result' && sid(v.sid) && CARDKB2_STATES.some(state => state === v.state)
    && (v.detail === undefined || (v.state === 'error' && isCardkb2Detail(v.detail)))
    && (v.recovery === undefined || ((v.state === 'ack' || (v.state === 'error' && v.detail !== undefined))
      && isCardkb2Recovery(v.recovery)))) return v as Cardkb2Result
  if (v.type === 'ai.submitted' && v.source === 'cardkb2' && sid(v.sid) && id(v.id, 1)
    && typeof v.text === 'string' && byteLength(v.text) <= MAX_BYTES && !invalidChar.test(v.text)) return v as Submitted
  if (v.type === 'error' && typeof v.code === 'string' && /^[A-Z][A-Z0-9_]{0,63}$/.test(v.code)
    && (v.client_id === undefined || uuid(v.client_id))) return v as ServerError
  return null
}

export function wsUrl(location: Pick<Location, 'protocol' | 'host'>): string {
  return `${location.protocol === 'https:' ? 'wss:' : 'ws:'}//${location.host}/studio/ws`
}
