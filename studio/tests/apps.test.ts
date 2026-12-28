import assert from 'node:assert/strict'
import { test } from 'node:test'
import { appDownloads, AppsHttpError, appValidation, canSubmitApp, createAppsApi, isTerminal, readyPackage } from '../src/apps.ts'
import type { AppJob, AppsConfig } from '../src/apps.ts'

const config = { backend: 'fixture', model: null, provider_url: null, sdk: '0.3', max_output_tokens: 0, max_jobs: 3, remaining: 2 } as const satisfies AppsConfig
const providerConfig = (backend: 'openai' | 'compatible'): AppsConfig => ({ ...config, backend,
  model: backend === 'openai' ? 'test-model' : 'test/model',
  provider_url: backend === 'openai' ? 'https://openai.invalid/v1/responses' : 'https://provider.invalid/v1/chat/completions',
  max_output_tokens: 512 })
const key = { app_id: 'sample_app', client_id: '6bab956b-0be8-4353-94fc-6ea66a780f34' }
const job: AppJob = { ...key, backend: 'fixture', stage: 'queued', stages: ['queued'], error: null, bytes: null, sha256: null }
const signal = new AbortController().signal

test('приложения: строгий app_id и длина описания в Unicode-символах', () => {
  for (const id of ['a', 'test_09', 'a'.repeat(48), 'snake_2']) assert.equal(appValidation(id, 'описание').appId, null)
  for (const id of ['', 'A', '_a', '1a', 'a-b', 'a ', 'a\n', 'я', 'a'.repeat(49), 'calc', 'snake', 'probe']) {
    assert.ok(appValidation(id, 'описание').appId, JSON.stringify(id))
  }
  for (const prompt of ['я', '🙂'.repeat(2000), 'строка\nвторая']) assert.equal(appValidation('a', prompt).prompt, null)
  for (const prompt of ['', '  ', 'a\0b', 'я'.repeat(2001)]) assert.ok(appValidation('a', prompt).prompt)
})

test('приложения: конфиг, бюджет и явное подтверждение обоих внешних провайдеров', () => {
  assert.equal(canSubmitApp(null, true), false)
  assert.equal(canSubmitApp({ ...config, remaining: 0 }, true), false)
  assert.equal(canSubmitApp(config, false), true)
  for (const backend of ['openai', 'compatible'] as const) {
    assert.equal(canSubmitApp(providerConfig(backend), false), false)
    assert.equal(canSubmitApp(providerConfig(backend), true), true)
  }
})

test('приложения: REST заголовок, точное тело POST и опрос по тому же client_id', async () => {
  const ready: AppJob = { ...job, stage: 'ready', stages: ['queued', 'compiling', 'ready'], bytes: 42, sha256: 'a'.repeat(64) }
  const expected = [
    { path: '/studio/apps/config', method: 'GET', body: undefined, data: config, status: 200 },
    { path: '/studio/apps', method: 'POST', body: { ...key, prompt: 'Привет\nмир' }, data: job, status: 202 },
    { path: `/studio/apps/${key.client_id}`, method: 'GET', body: undefined, data: ready, status: 200 },
    { path: '/studio/apps', method: 'POST', body: { ...key, prompt: 'Привет\nмир' }, data: ready, status: 200 },
  ]
  const api = createAppsApi(async (path, init) => {
    const request = expected.shift()
    assert.ok(request)
    assert.equal(path, request.path)
    assert.equal(init?.method, request.method)
    assert.equal(init?.signal, signal)
    const headers = new Headers(init?.headers)
    assert.equal(headers.get('X-RespectOS-Studio'), '1')
    assert.equal(headers.get('X-RespectOS-Model'), null)
    assert.equal(headers.get('X-RespectOS-Provider'), null)
    if (request.body) {
      assert.equal(headers.get('Content-Type'), 'application/json')
      assert.deepEqual(JSON.parse(String(init?.body)), request.body)
    } else assert.equal(init?.body, undefined)
    return Response.json(request.data, { status: request.status })
  })
  assert.deepEqual(await api.config(signal), config)
  assert.deepEqual(await api.submit(key, 'Привет\nмир', signal, config, false), job)
  assert.deepEqual(await api.job(key, signal, 'fixture'), ready)
  assert.deepEqual(await api.submit(key, 'Привет\nмир', signal, config, false), ready)
  assert.equal(expected.length, 0)
})

test('приложения: 404 конфига выключает форму, API-ошибки сохраняют код, чужой job отклоняется', async () => {
  const api = createAppsApi(async () => Response.json({ detail: 'NOT_FOUND' }, { status: 404 }))
  assert.equal(await api.config(signal), null)
  await assert.rejects(api.job(key, signal, 'fixture'), (error: unknown) => error instanceof AppsHttpError && error.status === 404 && error.code === 'NOT_FOUND')
  const limit = createAppsApi(async () => Response.json({ detail: 'BUDGET_EXHAUSTED' }, { status: 429 }))
  await assert.rejects(limit.submit(key, 'prompt', signal, config, false), { code: 'BUDGET_EXHAUSTED', status: 429 })
  const foreign = createAppsApi(async () => Response.json({ ...job, client_id: 'other' }))
  await assert.rejects(foreign.job(key, signal, 'fixture'), SyntaxError)
  const invalid = createAppsApi(async () => Response.json({ ...config, remaining: '2' }))
  await assert.rejects(invalid.config(signal), SyntaxError)
})

test('приложения: fail closed для старого SDK и неполного или некорректного конфига', async () => {
  const external = providerConfig('compatible')
  for (const value of [
    { ...config, sdk: '0.1' }, { ...config, provider_url: undefined }, { ...config, provider_url: 'https://provider.invalid' },
    { ...config, max_output_tokens: null }, { ...config, remaining: 4 },
    { ...external, model: null }, { ...external, model: 'with\nnewline' }, { ...external, max_output_tokens: 0 },
    { ...external, provider_url: null }, { ...external, provider_url: 'https://user:pass@provider.invalid' },
    { ...external, provider_url: '/v1/chat/completions' }, { ...external, provider_url: 'https://provider.invalid/#example' },
    { ...external, provider_url: 'http://provider.invalid/v1/chat/completions' }, { ...external, provider_url: 'https://provider.invalid/v1?query=value' },
  ]) {
    await assert.rejects(createAppsApi(async () => Response.json(value)).config(signal), SyntaxError)
  }
})

test('приложения: оба внешних POST требуют согласия и передают модель и адрес без модификаций', async () => {
  for (const backend of ['openai', 'compatible'] as const) {
    const external = providerConfig(backend)
    let posts = 0
    const api = createAppsApi(async (path, init) => {
      assert.equal(init?.mode, 'same-origin')
      assert.equal(init?.redirect, 'error')
      const headers = new Headers(init?.headers)
      if (init?.method === 'POST') {
        posts++
        assert.equal(path, '/studio/apps')
        assert.deepEqual(JSON.parse(String(init.body)), { ...key, prompt: 'Описание' })
        assert.equal(headers.get('X-RespectOS-Model'), external.model)
        assert.equal(headers.get('X-RespectOS-Provider'), external.provider_url)
        return Response.json({ ...job, backend }, { status: 202 })
      }
      assert.equal(headers.get('X-RespectOS-Model'), null)
      assert.equal(headers.get('X-RespectOS-Provider'), null)
      return Response.json(path === '/studio/apps/config' ? external : { ...job, backend })
    })
    assert.deepEqual(await api.config(signal), external)
    await assert.rejects(api.submit(key, 'Описание', signal, external, false))
    assert.equal(posts, 0)
    assert.equal((await api.submit(key, 'Описание', signal, external, true)).backend, backend)
    assert.equal((await api.job(key, signal, backend)).backend, backend)
    await assert.rejects(api.job(key, signal, 'fixture'), SyntaxError)
    assert.equal(posts, 1)
  }
})

test('приложения: только ready открывает ссылки; ready и failed завершают опрос', () => {
  for (const stage of ['queued', 'generating', 'compiling', 'validating', 'packaging', 'failed'] as const) {
    assert.equal(appDownloads({ ...job, stage }), null)
    assert.equal(isTerminal({ ...job, stage }), stage === 'failed')
  }
  const ready = { ...job, stage: 'ready' } as const
  assert.equal(isTerminal(ready), true)
  assert.deepEqual(appDownloads(ready), { source: `/studio/apps/${key.client_id}/source`, package: `/studio/apps/${key.client_id}/package` })
})

const pkg = { ...key, bytes: 42, sha256: 'a'.repeat(64) }
const running = { stage: 'running', app_id: pkg.app_id, sha256: pkg.sha256 }

test('RAM: GET архива и один POST точного SHA без заголовков модели и провайдера', async () => {
  const expected = [
    { path: '/studio/apps/device', method: 'GET', body: undefined, data: { enabled: true, packages: [pkg] } },
    { path: `/studio/apps/${key.client_id}/install`, method: 'POST', body: { sha256: pkg.sha256, run: true }, data: running },
  ]
  const api = createAppsApi(async (path, init) => {
    const request = expected.shift()
    assert.ok(request)
    assert.equal(path, request.path)
    assert.equal(init?.method, request.method)
    assert.equal(init?.signal, signal)
    assert.equal(init?.cache, 'no-store')
    assert.equal(init?.mode, 'same-origin')
    assert.equal(init?.redirect, 'error')
    const headers = new Headers(init?.headers)
    assert.equal(headers.get('X-RespectOS-Studio'), '1')
    assert.equal(headers.get('X-RespectOS-Model'), null)
    assert.equal(headers.get('X-RespectOS-Provider'), null)
    assert.equal(headers.get('Content-Type'), request.body ? 'application/json' : null)
    assert.deepEqual(init?.body && JSON.parse(String(init.body)), request.body)
    return Response.json(request.data)
  })
  assert.deepEqual(await api.device(signal), { enabled: true, packages: [pkg] })
  assert.deepEqual(await api.install(pkg, signal), running)
  assert.equal(expected.length, 0)
})

test('RAM: целостность списка, лимит 20, disabled и 404 старого сервера', async () => {
  const packages = Array.from({ length: 20 }, (_, i) => ({ ...pkg, client_id: `${pkg.client_id.slice(0, -2)}${i.toString(16).padStart(2, '0')}` }))
  const device = (value: unknown) => createAppsApi(async () => Response.json(value)).device(signal)
  assert.deepEqual(await device({ enabled: true, packages }), { enabled: true, packages })
  assert.deepEqual(await device({ enabled: false, packages: [] }), { enabled: false, packages: [] })
  for (const value of [
    { enabled: 'true', packages: [] }, { enabled: true }, { enabled: false, packages: [pkg] },
    { enabled: true, packages: [...packages, pkg] }, { enabled: true, packages: [pkg, pkg] },
    ...[{ sha256: 'short' }, { bytes: 0 }, { app_id: 'snake' }, { client_id: '../device' }]
      .map(change => ({ enabled: true, packages: [{ ...pkg, ...change }] })),
  ]) await assert.rejects(device(value), SyntaxError)
  let requests = 0
  const old = createAppsApi(async () => { requests++; return Response.json({ detail: 'UNKNOWN_JOB' }, { status: 404 }) })
  assert.equal(await old.device(signal), null)
  assert.equal(requests, 1)
})

test('RAM: только валидный ready пригоден, только 200 running с теми же ID и SHA подтверждает запуск', async () => {
  const ready: AppJob = { ...job, ...pkg, stage: 'ready' }
  assert.deepEqual(readyPackage(ready), pkg)
  assert.equal(readyPackage(job), null)
  assert.equal(readyPackage({ ...ready, sha256: null }), null)
  for (const data of [{}, { ...running, stage: 'ready' }, { ...running, sha256: 'b'.repeat(64) }, { ...running, app_id: 'other' }]) {
    await assert.rejects(createAppsApi(async () => Response.json(data)).install(pkg, signal), SyntaxError)
  }
  for (const [status, code] of [[202, 'HTTP_ERROR'], [409, 'SHA_MISMATCH'], [503, 'DEVICE_UNAVAILABLE']] as const) {
    let posts = 0
    const api = createAppsApi(async () => { posts++; return Response.json({ ...running, detail: code }, { status }) })
    await assert.rejects(api.install(pkg, signal), { status, code })
    assert.equal(posts, 1)
  }
})
