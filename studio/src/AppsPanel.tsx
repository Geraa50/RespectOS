import { useEffect, useRef, useState } from 'react'
import { appDownloads, appsErrorMessage, AppsHttpError, appValidation, canSubmitApp, createAppsApi, isTerminal, promptLength, stageLabel } from './apps.ts'
import type { AppJob, AppsConfig, JobKey } from './apps.ts'
import { DeviceApps } from './DeviceApps.tsx'

const api = createAppsApi()
const POLL_MS = 1000
type Tracking = JobKey & Pick<AppJob, 'backend'>
type ConfigState = { state: 'loading' } | { state: 'loaded'; config: AppsConfig | null } | { state: 'error'; message: string }

export function AppsPanel() {
  const [configState, setConfigState] = useState<ConfigState>({ state: 'loading' })
  const [configVersion, setConfigVersion] = useState(0)
  const [appId, setAppId] = useState('')
  const [prompt, setPrompt] = useState('')
  const [confirmed, setConfirmed] = useState(false)
  const [posting, setPosting] = useState(false)
  const [tracking, setTracking] = useState<Tracking>()
  const [job, setJob] = useState<AppJob>()
  const [postError, setPostError] = useState<string>()
  const [pollError, setPollError] = useState<{ message: string; missing: boolean }>()
  const postController = useRef<AbortController | null>(null)
  const config = configState.state === 'loaded' ? configState.config : null
  const external = config && config.backend !== 'fixture' ? config : null
  const busy = posting || tracking !== undefined
  const validation = appValidation(appId, prompt)
  const allowed = !busy && !validation.appId && !validation.prompt && canSubmitApp(config, confirmed)
  const downloads = job && appDownloads(job)

  function refreshConfig() {
    setConfigState({ state: 'loading' })
    setConfirmed(false)
    setConfigVersion(version => version + 1)
  }

  useEffect(() => {
    const controller = new AbortController()
    void api.config(controller.signal).then(config => {
      if (!controller.signal.aborted) setConfigState({ state: 'loaded', config })
    }, error => {
      if (!controller.signal.aborted) setConfigState({ state: 'error', message: appsErrorMessage(error) })
    })
    return () => controller.abort()
  }, [configVersion])

  useEffect(() => () => postController.current?.abort(), [])

  useEffect(() => {
    if (!tracking || pollError) return
    const key = tracking
    const controller = new AbortController()
    let timer: ReturnType<typeof setTimeout>
    async function poll() {
      try {
        const next = await api.job(key, controller.signal, key.backend)
        if (controller.signal.aborted) return
        setJob(next)
        setPostError(undefined)
        if (isTerminal(next)) {
          setTracking(undefined)
          refreshConfig()
        } else timer = setTimeout(poll, POLL_MS)
      } catch (error) {
        if (!controller.signal.aborted) setPollError({
          message: appsErrorMessage(error), missing: error instanceof AppsHttpError && error.status === 404,
        })
      }
    }
    timer = setTimeout(poll, POLL_MS)
    return () => { clearTimeout(timer); controller.abort() }
  }, [tracking, pollError])

  async function submit() {
    if (!config || !allowed || postController.current) return
    const key = { app_id: appId, client_id: crypto.randomUUID() }
    const controller = new AbortController()
    postController.current = controller
    setPosting(true)
    setJob(undefined)
    setPostError(undefined)
    setConfirmed(false)
    try {
      const next = await api.submit(key, prompt, controller.signal, config, confirmed)
      if (controller.signal.aborted) return
      setJob(next)
      if (isTerminal(next)) refreshConfig()
      else setTracking({ ...key, backend: config.backend })
    } catch (error) {
      if (controller.signal.aborted) return
      const message = appsErrorMessage(error)
      if (error instanceof AppsHttpError && error.status >= 400 && error.status < 500) {
        setPostError(`Сервер отклонил запрос: ${message}`)
        refreshConfig()
      } else {
        setPostError(`Приём запроса не подтверждён: ${message} Проверяем статус без повторной отправки.`)
        setTracking({ ...key, backend: config.backend })
      }
    } finally {
      postController.current = null
      if (!controller.signal.aborted) setPosting(false)
    }
  }

  return (
    <main className="apps-view">
      <section className="panel" aria-labelledby="apps-title">
        <h2 id="apps-title">Приложения RespectOS</h2>
        <p>Сборка C → WASM → HYPE выполняется на ПК без платы и не устанавливает приложение. Тестовый stub S01 к этой сборке не относится.</p>
        {configState.state === 'loading' && <p role="status">Проверяем доступность API приложений…</p>}
        {configState.state === 'error' && <>
          <p role="alert" className="alert">{configState.message}</p>
          <button type="button" onClick={refreshConfig}>Проверить доступность API</button>
        </>}
        {configState.state === 'loaded' && !config && <p role="status">Генерация приложений недоступна на этом сервере.</p>}
        {config && <>
          {config.backend === 'fixture' ? (
            <p><strong>fixture · без модели.</strong> Сервер собирает <code>sdk/examples/counter.c</code>; описание не меняет исходник и не отправляется провайдеру.</p>
          ) : <div id="apps-provider" className="apps-provider">
            <p><strong>{config.backend === 'openai' ? 'OpenAI' : 'Совместимый API · Chat Completions'}</strong>. Studio отправит описание локальному серверу, а он — провайдеру для генерации полного исходника C, не параметров шаблона. Запрос может расходовать бюджет.</p>
            <ul>
              <li>Адрес провайдера: <code>{config.provider_url}</code></li>
              <li>Модель: <code>{config.model}</code></li>
              <li>Лимит токенов ответа: <strong>{config.max_output_tokens}</strong></li>
            </ul>
          </div>}
          <p>SDK {config.sdk}: <code>os_clear</code>, <code>os_present</code>, <code>os_text</code> и <code>os_number</code>. Экран: 8 строк по 24 символа ASCII. Клавиши ASCII; <kbd>q</kbd> завершает приложение в оболочке и не передаётся в C-код.</p>
          <p>Осталось заданий: {config.remaining} из {config.max_jobs}.</p>
          {config.remaining === 0 && <p>Лимит заданий исчерпан.</p>}
        </>}
        <form onSubmit={event => event.preventDefault()}>
          <fieldset className="apps-fields" disabled={!config || config.remaining === 0 || busy}>
            <label htmlFor="app-id">Идентификатор приложения (app_id)</label>
            <input id="app-id" value={appId} onChange={event => { setAppId(event.target.value); setConfirmed(false) }} autoCapitalize="none" autoComplete="off" spellCheck={false} aria-invalid={!!appId && !!validation.appId} aria-describedby="app-id-hint" />
            <p className="muted" id="app-id-hint">{validation.appId ?? 'Допустимый идентификатор.'}</p>
            <label htmlFor="app-prompt">Описание приложения</label>
            <textarea id="app-prompt" rows={5} value={prompt} onChange={event => { setPrompt(event.target.value); setConfirmed(false) }} aria-invalid={!!prompt && !!validation.prompt} aria-describedby="app-prompt-hint" />
            <p className="muted" id="app-prompt-hint">{promptLength(prompt)} / 2000 символов{validation.prompt ? ` · ${validation.prompt}` : ''}</p>
            {external && <label className="apps-consent">
              <input type="checkbox" checked={confirmed} onChange={event => setConfirmed(event.target.checked)} aria-describedby="apps-provider" />
              Подтверждаю отправку этого описания по указанному адресу, с указанной моделью и лимитом токенов
            </label>}
            <button type="button" disabled={!allowed} onClick={submit}>{external ? 'Сгенерировать C и собрать приложение' : 'Собрать приложение'}</button>
          </fieldset>
        </form>
        {postError && <p role="alert" className="alert">{postError}</p>}
        {pollError && <div className="apps-actions">
          <p role="alert" className="alert">Не удалось получить статус: {pollError.message}</p>
          <button type="button" onClick={() => setPollError(undefined)}>Повторить проверку статуса</button>
          {pollError.missing && <button type="button" onClick={() => {
            setTracking(undefined)
            setPollError(undefined)
            setPostError('Задание не найдено при проверке статуса. Повторной отправки не было.')
            refreshConfig()
          }}>Закрыть отслеживание</button>}
        </div>}
        <div role="status" className="apps-result">
          {posting && <p>Отправляем запрос…</p>}
          {tracking && !job && !pollError && <p>Ожидаем статус задания…</p>}
          {job && <>
            <h3>Задание: <code>{job.app_id}</code> · {job.backend}</h3>
            <p>Статус: <strong>{stageLabel(job.stage)}</strong></p>
            {job.stages.length > 0 && <ol className="phases" aria-label="Этапы задания">{job.stages.map((stage, index) => <li key={index}>{stageLabel(stage)}</li>)}</ol>}
            {job.stage === 'failed' && <p className="alert">Ошибка задания: {job.error ?? 'не указана сервером'}</p>}
            {downloads && <>
              {job.bytes !== null && <p>Размер: {job.bytes} байт</p>}
              {job.sha256 !== null && <p>SHA-256: <code>{job.sha256}</code></p>}
              <div className="apps-actions">
                <a href={downloads.source} download={`${job.app_id}.c`}>Скачать исходник C</a>
                <a href={downloads.package} download={`${job.app_id}.hype`}>Скачать пакет HYPE</a>
              </div>
              <p>Артефакты готовы к скачиванию. Скачивание не устанавливает приложение на устройство.</p>
            </>}
          </>}
        </div>
      </section>
      <DeviceApps job={job} />
    </main>
  )
}
