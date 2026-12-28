export const APPS_PATH = '/studio/apps'

export const stageLabels = {
  queued: 'В очереди',
  generating: 'Подготовка исходника C',
  compiling: 'Компиляция C → WASM',
  validating: 'Проверка WASM',
  packaging: 'Упаковка HYPE',
  ready: 'Готово',
  failed: 'Сборка не завершена',
} as const

type Stage = keyof typeof stageLabels
type ExternalBackend = 'openai' | 'compatible'
type Backend = 'fixture' | ExternalBackend
export type AppsConfig = { sdk: '0.3'; max_output_tokens: number; max_jobs: number; remaining: number } & (
  { backend: 'fixture'; model: null; provider_url: null } |
  { backend: ExternalBackend; model: string; provider_url: string }
)
export type AppRequest = { app_id: string; prompt: string; client_id: string }
export type JobKey = Omit<AppRequest, 'prompt'>
export type AppJob = JobKey & {
  backend: Backend; stage: Stage; stages: Stage[]; error: string | null; bytes: number | null; sha256: string | null
}
export type AppPackage = JobKey & { bytes: number; sha256: string }
export type AppsDevice = { enabled: boolean; packages: AppPackage[] }
type InstallResult = Pick<AppPackage, 'app_id' | 'sha256'> & { stage: 'running' }

const reservedIds = new Set(['calc', 'snake', 'probe'])
const validId = (id: string) => /^[a-z][a-z0-9_]{0,47}$/.test(id) && !reservedIds.has(id)
export const promptLength = (prompt: string) => Array.from(prompt).length

export function appValidation(appId: string, prompt: string) {
  const length = promptLength(prompt)
  return {
    appId: validId(appId) ? null : 'Начните со строчной латинской буквы. Допустимы a–z, 0–9 и _, до 48 знаков. calc, snake и probe зарезервированы.',
    prompt: prompt.trim() && length <= 2000 && !prompt.includes('\0') ? null : 'Введите непустое описание до 2000 символов без нулевых символов.',
  }
}

export function canSubmitApp(config: AppsConfig | null, confirmed: boolean) {
  return config !== null && config.remaining > 0 && (config.backend === 'fixture' || confirmed)
}

export function isTerminal(job: AppJob) {
  return job.stage === 'ready' || job.stage === 'failed'
}

const jobPath = (clientId: string) => `${APPS_PATH}/${encodeURIComponent(clientId)}`

export function appDownloads(job: AppJob) {
  if (job.stage !== 'ready') return null
  const path = jobPath(job.client_id)
  return { source: `${path}/source`, package: `${path}/package` }
}

const record = (value: unknown): Record<string, unknown> =>
  typeof value === 'object' && value !== null ? value as Record<string, unknown> : {}
const counter = (value: unknown): value is number => typeof value === 'number' && Number.isSafeInteger(value) && value >= 0
const nullableString = (value: unknown): value is string | null => value === null || typeof value === 'string'
const isStage = (value: unknown): value is Stage => typeof value === 'string' && Object.hasOwn(stageLabels, value)
export const stageLabel = (value: Stage) => stageLabels[value]

function parsePackage(value: unknown): AppPackage {
  const { client_id, app_id, sha256, bytes } = record(value)
  if (typeof client_id !== 'string' || !/^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/.test(client_id) ||
      typeof app_id !== 'string' || !validId(app_id) || typeof sha256 !== 'string' || !/^[0-9a-f]{64}$/.test(sha256) ||
      !counter(bytes) || bytes === 0) throw new SyntaxError('package')
  return { client_id, app_id, sha256, bytes }
}

export function readyPackage(job: AppJob | undefined): AppPackage | null {
  if (job?.stage !== 'ready') return null
  try { return parsePackage(job) } catch { return null }
}

function isProviderUrl(value: unknown): value is string {
  if (typeof value !== 'string' || !/^https:\/\/[^/]+\/.+/.test(value) || /[^\x21-\x7e]|[?#\\]/.test(value)) return false
  try {
    const url = new URL(value)
    return !!url.hostname && !url.username && !url.password && !/^https:\/\/[^/]*@/.test(value)
  } catch {
    return false
  }
}

export class AppsHttpError extends Error {
  readonly status: number
  readonly code: string

  constructor(status: number, code: string) {
    super(code)
    this.status = status
    this.code = code
  }
}

export function appsErrorMessage(error: unknown) {
  if (error instanceof AppsHttpError) return `HTTP ${error.status} · ${error.code}`
  if (error instanceof SyntaxError && error.message === 'config') return 'Несовместимая конфигурация API приложений: требуется контракт SDK 0.3.'
  if (error instanceof SyntaxError) return 'Некорректный ответ API приложений.'
  return 'Не удалось связаться с API приложений.'
}

export function createAppsApi(fetcher: typeof fetch = fetch) {
  async function request(path: string, method: 'GET' | 'POST', signal: AbortSignal, body?: AppRequest | { sha256: string; run: true },
    confirmation?: { model: string; provider_url: string }, acceptQueued = false) {
    const response = await fetcher(path, {
      method, signal, cache: 'no-store', mode: 'same-origin', redirect: 'error',
      headers: { 'X-RespectOS-Studio': '1', ...(body ? { 'Content-Type': 'application/json' } : {}),
        ...(confirmation ? { 'X-RespectOS-Model': confirmation.model, 'X-RespectOS-Provider': confirmation.provider_url } : {}) },
      body: body && JSON.stringify(body),
    })
    if (response.status !== 200 && !(acceptQueued && response.status === 202)) {
      const { detail } = record(await response.json().catch(() => null))
      throw new AppsHttpError(response.status, typeof detail === 'string' && /^[A-Z][A-Z0-9_]*$/.test(detail) ? detail : 'HTTP_ERROR')
    }
    return record(await response.json())
  }

  function parseJob(value: Record<string, unknown>, key: JobKey, expectedBackend: Backend): AppJob {
    const { client_id, app_id, backend, stage, stages, error, bytes, sha256 } = value
    if (client_id !== key.client_id || app_id !== key.app_id || backend !== expectedBackend ||
        !isStage(stage) || !Array.isArray(stages) || !stages.every(isStage) || stages.at(-1) !== stage ||
        !nullableString(error) || !(bytes === null || counter(bytes)) || !nullableString(sha256)) throw new SyntaxError('job')
    return { client_id, app_id, backend: expectedBackend, stage, stages, error, bytes, sha256 }
  }

  return {
    async config(signal: AbortSignal): Promise<AppsConfig | null> {
      const value = await request(`${APPS_PATH}/config`, 'GET', signal).catch(error => {
        if (error instanceof AppsHttpError && error.status === 404) return null
        throw error
      })
      if (!value) return null
      const { backend, model, provider_url, sdk, max_output_tokens, max_jobs, remaining } = value
      if (sdk !== '0.3' || !counter(max_output_tokens) || !counter(max_jobs) || !counter(remaining) ||
          remaining > max_jobs) throw new SyntaxError('config')
      const limits = { sdk, max_output_tokens, max_jobs, remaining } as const
      if (backend === 'fixture' && model === null && provider_url === null) return { ...limits, backend, model, provider_url }
      if ((backend === 'openai' || backend === 'compatible') && typeof model === 'string' &&
          (backend === 'openai' ? /^[a-z\d._-]{1,128}$/i : /^[a-z\d._:/-]{1,128}$/i).test(model) &&
          isProviderUrl(provider_url) && max_output_tokens > 0) {
        return { ...limits, backend, model, provider_url }
      }
      throw new SyntaxError('config')
    },
    async device(signal: AbortSignal): Promise<AppsDevice | null> {
      const value = await request(`${APPS_PATH}/device`, 'GET', signal).catch(error => {
        if (error instanceof AppsHttpError && error.status === 404) return null
        throw error
      })
      if (!value) return null
      const { enabled, packages } = value
      if (typeof enabled !== 'boolean' || !Array.isArray(packages) || packages.length > 20 ||
          (!enabled && packages.length !== 0)) throw new SyntaxError('device')
      const parsed = packages.map(parsePackage)
      if (new Set(parsed.map(pkg => pkg.client_id)).size !== parsed.length) throw new SyntaxError('device')
      return { enabled, packages: parsed }
    },
    async install(pkg: AppPackage, signal: AbortSignal): Promise<InstallResult> {
      const { client_id, app_id, sha256 } = parsePackage(pkg)
      const value = await request(`${jobPath(client_id)}/install`, 'POST', signal, { sha256, run: true })
      if (value.stage !== 'running' || value.app_id !== app_id || value.sha256 !== sha256) throw new SyntaxError('install')
      return { stage: 'running', app_id, sha256 }
    },
    async submit(key: JobKey, prompt: string, signal: AbortSignal, config: AppsConfig, confirmed: boolean) {
      if (!canSubmitApp(config, confirmed)) throw new Error('Submission not confirmed or unavailable')
      const { app_id, client_id } = key
      const confirmation = config.backend === 'fixture' ? undefined : config
      return parseJob(await request(APPS_PATH, 'POST', signal, { app_id, prompt, client_id }, confirmation, true), key, config.backend)
    },
    async job(key: JobKey, signal: AbortSignal, backend: Backend) {
      return parseJob(await request(jobPath(key.client_id), 'GET', signal), key, backend)
    },
  }
}
