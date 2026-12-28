import { useEffect, useRef, useState } from 'react'
import { appsErrorMessage, createAppsApi, readyPackage } from './apps.ts'
import type { AppJob, AppPackage, AppsDevice } from './apps.ts'

const api = createAppsApi()
type DeviceState = { state: 'loading' | 'unsupported' } | { state: 'loaded'; device: AppsDevice } | { state: 'error'; message: string }
type Attempt = { pkg: AppPackage } & ({ state: 'pending' | 'confirmed' } | { state: 'unconfirmed'; message: string })

function samePackage(a: AppPackage | null, b: AppPackage) {
  return a !== null && a.client_id === b.client_id && a.app_id === b.app_id && a.sha256 === b.sha256
}

export function DeviceApps({ job }: { job: AppJob | undefined }) {
  const [deviceState, setDeviceState] = useState<DeviceState>({ state: 'loading' })
  const [version, setVersion] = useState(0)
  const [selection, setSelection] = useState<AppPackage>()
  const [attempt, setAttempt] = useState<Attempt>()
  const inFlight = useRef<AbortController | null>(null)
  const device = deviceState.state === 'loaded' ? deviceState.device : null
  const current = readyPackage(job)
  const archive = device?.packages ?? []
  const selected = device?.enabled && selection &&
    (samePackage(current, selection) || archive.some(pkg => samePackage(pkg, selection))) ? selection : undefined
  const pending = attempt?.state === 'pending'

  useEffect(() => {
    const controller = new AbortController()
    void api.device(controller.signal).then(result => {
      if (!controller.signal.aborted) setDeviceState(result ? { state: 'loaded', device: result } : { state: 'unsupported' })
    }, error => {
      if (!controller.signal.aborted) setDeviceState({ state: 'error', message: appsErrorMessage(error) })
    })
    return () => controller.abort()
  }, [version])

  useEffect(() => () => inFlight.current?.abort(), [])

  function refresh() {
    if (inFlight.current) return
    setSelection(undefined)
    setDeviceState({ state: 'loading' })
    setVersion(value => value + 1)
  }

  async function install() {
    if (!selected || inFlight.current) return
    const pkg = selected
    const controller = new AbortController()
    inFlight.current = controller
    setSelection(undefined)
    setAttempt({ pkg, state: 'pending' })
    try {
      await api.install(pkg, controller.signal)
      if (!controller.signal.aborted) setAttempt({ pkg, state: 'confirmed' })
    } catch (error) {
      if (controller.signal.aborted) return
      setAttempt({ pkg, state: 'unconfirmed', message: appsErrorMessage(error) })
    } finally {
      inFlight.current = null
    }
  }

  function packageRow(pkg: AppPackage, isCurrent = false) {
    return <li key={pkg.client_id}>
      {isCurrent && <strong>Текущая сборка · </strong>}
      <code>{pkg.app_id}</code> · {pkg.bytes} байт · SHA-256: <code>{pkg.sha256}</code>{' '}
      <button type="button" disabled={pending || !!selected} onClick={() => setSelection(pkg)}>Установить в RAM и запустить</button>
    </li>
  }

  return <section className="panel" aria-labelledby="apps-device-title">
    <h2 id="apps-device-title">Запуск приложений в RAM</h2>
    <p>Пакеты из архива успешных сборок S03. Установка в RAM и запуск выполняются только по подтверждённому запросу, без записи во Flash.</p>
    <button type="button" disabled={deviceState.state === 'loading' || pending} onClick={refresh}>Обновить список пакетов</button>
    {deviceState.state === 'loading' && <p role="status">Загружаем список пакетов…</p>}
    {deviceState.state === 'unsupported' && <p role="status">Этот сервер не поддерживает API установки в RAM.</p>}
    {deviceState.state === 'error' && <p role="alert" className="alert">Не удалось получить список пакетов: {deviceState.message}</p>}
    {device?.enabled === false && <p role="status">Установка в RAM отключена на сервере.</p>}
    {device?.enabled && <>
      {archive.length === 0 && <p>В архивном списке пока нет пакетов.</p>}
      {(current || archive.length > 0) && <ul aria-label="Пакеты для запуска">
        {current && packageRow(current, true)}
        {archive.filter(pkg => !samePackage(current, pkg)).map(pkg => packageRow(pkg))}
      </ul>}
    </>}
    {selected && <div role="group" aria-labelledby="apps-install-confirm">
      <h3 id="apps-install-confirm">Подтвердите установку в RAM и запуск</h3>
      <p>app_id: <code>{selected.app_id}</code> · client_id: <code>{selected.client_id}</code> · SHA-256: <code>{selected.sha256}</code></p>
      <div className="apps-actions">
        <button type="button" onClick={install}>Подтвердить установку и запуск</button>
        <button type="button" onClick={() => setSelection(undefined)}>Отмена</button>
      </div>
    </div>}
    {attempt && <div role={attempt.state === 'unconfirmed' ? 'alert' : 'status'} className="apps-result">
      <p>app_id: <code>{attempt.pkg.app_id}</code> · SHA-256: <code>{attempt.pkg.sha256}</code></p>
      {attempt.state === 'pending' && <p>Запрос отправлен. Ожидаем подтверждение установки и запуска…</p>}
      {attempt.state === 'confirmed' && <p>Сервер подтвердил запуск в RAM. Это не проверка LCD и не подтверждение того, что приложение всё ещё работает.</p>}
      {attempt.state === 'unconfirmed' && <p className="alert">Запуск не подтверждён: {attempt.message} Автоматического повтора не было.</p>}
    </div>}
  </section>
}
