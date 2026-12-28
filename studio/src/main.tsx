import { useEffect, useState } from 'react'
import { createRoot } from 'react-dom/client'
import { AppsPanel } from './AppsPanel.tsx'
import { now, useConnection } from './connection.ts'
import { labels, pairOffer, pairSeconds, probeSid, rowKey, usbLabels, wsLabels } from './model.ts'
import type { Row } from './model.ts'
import { byteLength, MAX_BYTES, textError } from './protocol.ts'
import type { Cardkb2Error, Cardkb2State } from './protocol.ts'
import './style.css'

const source = (row: Row) => row.source === 'browser' ? 'Studio' : 'CardKB2'
const phases = ['accepted', 'done', 'shown'] as const
const cardkb2Labels: Record<Cardkb2State | 'timeout' | 'send_failed', string> = {
  ack: 'ACK — чтение прошло успешно.',
  error: 'Ошибка чтения.',
  not_polled: 'Опрос ещё не выполнялся.',
  unknown: 'Мост не смог определить результат чтения.',
  busy: 'Мост занят: проверка не выполнена.',
  not_paired: 'Мост не подтвердил сопряжение: проверка не выполнена.',
  timeout: 'Таймаут: Studio не получила ответ вовремя. Результат неизвестен. Повтор доступен после переподключения или смены сеанса.',
  send_failed: 'Не удалось отправить запрос проверки.',
}
const cardkb2ErrorLabels: Record<Cardkb2Error, string> = {
  init: 'тайминги I²C не инициализированы',
  scl: 'таймаут ожидания SCL',
  sda: 'линия SDA осталась на низком уровне перед START',
  nack: 'нет ACK на адрес 0x5F',
  release: 'линия SDA осталась на низком уровне при её отпускании для NACK со стороны мастера',
  stop: 'ошибка при формировании STOP',
}

function usePairClock(deadline: number | undefined) {
  const [clock, setClock] = useState(0)
  useEffect(() => {
    if (deadline === undefined) return
    let timer: ReturnType<typeof setTimeout>
    function tick(end: number) {
      const current = performance.now()
      setClock(current)
      if (current < end) {
        const remaining = end - current
        timer = setTimeout(() => tick(end), remaining % 1000 || 1000)
      }
    }
    tick(deadline)
    return () => clearTimeout(timer)
  }, [deadline])
  return clock
}

function App() {
  const [view, setView] = useState<'s01' | 'apps'>('s01')
  const [appsOpened, setAppsOpened] = useState(false)
  const { model, send, dispatch, checkCardkb2 } = useConnection()
  const { ws, fresh, snapshot, rows, logs, pairSent, globalError, probe } = model
  const [text, setText] = useState('')
  const [selected, setSelected] = useState<string>()
  const [sendError, setSendError] = useState<string>()
  const sid = fresh ? snapshot?.sid : null
  const paired = ws === 'open' && fresh && snapshot?.usb === 'paired' && !!sid
  const canProbe = !!probeSid(model)
  const offer = pairOffer(model)
  const pairing = offer?.pairing
  const clock = usePairClock(offer ? model.pairDeadline : undefined)
  const seconds = pairSeconds(model, clock)
  const canPair = !!offer && !pairSent && !pairing?.user_confirm && seconds !== 0
  const validation = textError(text)
  const row = rows.find(item => rowKey(item) === selected) ?? [...rows].reverse().find(item => item.sid === sid)
  const phase = row ? phases.findIndex(state => state === row.state) : -1

  function submit() {
    if (!paired || !sid || validation) return
    const clientId = crypto.randomUUID()
    if (!send({ v: 1, type: 'ai.request', sid, client_id: clientId, text })) {
      setSendError('Не удалось отправить: нет связи с сервером.')
      return
    }
    dispatch({ type: 'request', sid, clientId, text, at: now() })
    setSelected(`${sid}:${clientId}`)
    setSendError(undefined)
    setText('')
  }

  function confirm() {
    if (!offer || !canPair || pairSeconds(model, performance.now()) === 0) return
    if (send({ v: 1, type: 'pair.confirm', sid: offer.sid })) {
      dispatch({ type: 'pair', at: now() })
      setSendError(undefined)
    } else setSendError('Не удалось отправить подтверждение: нет связи с сервером.')
  }

  return (
    <>
      <header className="top">
        <div className="branding"><span className="mark" aria-hidden="true">&gt;_</span><div><h1>RespectOS Studio</h1><p>{view === 's01' ? 'S01 / ROSP/1' : 'Приложения / REST'}</p></div></div>
        <nav className="studio-views" aria-label="Разделы Studio">
          <button type="button" aria-pressed={view === 's01'} onClick={() => setView('s01')}>Чат S01</button>
          <button type="button" aria-pressed={view === 'apps'} onClick={() => { setAppsOpened(true); setView('apps') }}>Приложения</button>
        </nav>
        <div className="indicators" hidden={view !== 's01'} aria-label="Состояние связи" aria-live="polite">
          <span className="chip" data-live={ws === 'open'}>WS: {wsLabels[ws]}</span>
          <span className="chip" data-live={fresh && snapshot?.usb === 'paired'}>USB: {snapshot ? `${usbLabels[snapshot.usb]}${fresh ? '' : ' (устарело)'}` : 'Неизвестен'}</span>
          <span className="chip">Режим: {snapshot?.mode ?? 'Неизвестен'}{snapshot?.mode && !fresh ? ' (устарел)' : ''}</span>
          <span className="chip stub">stub · без модели</span>
        </div>
      </header>
      <main className="workbench" hidden={view !== 's01'}>
        <aside className="panel device" aria-labelledby="device-title">
          <h2 id="device-title">Устройство</h2>
          <p>StickS3 <span className="muted">/ CardKB2</span></p>
          <dl><dt>Сеанс</dt><dd><code>{snapshot?.sid ?? '—'}</code>{snapshot?.sid && !fresh ? ' (устарел)' : ''}</dd></dl>
          <nav aria-label="Разделы S01"><a href="#requests">Запросы</a><a href="#task">Задание</a><a href="#journal">Журнал</a></nav>
          {fresh && snapshot?.usb === 'pairing' && (
            <section className="pairing" aria-labelledby="pair-title">
              <h3 id="pair-title">Сопряжение</h3>
              {offer ? <>
                <p>Сверьте код на LCD, нажмите Enter на CardKB2 и подтвердите в Studio.</p>
                <p className="code"><code>{offer.code}</code></p>
                <p className="muted">Если сопряжение не завершено, код меняется через 60 секунд.</p>
                {seconds === undefined ? <p className="muted">Мост не передаёт остаток времени.</p> : <>
                  <p role="timer">До смены кода: {seconds} с</p>
                  {seconds === 0 && <p>Срок кода истёк. Ожидаем новый код.</p>}
                </>}
                <ul aria-label="Признаки сопряжения" aria-live="polite">
                  <li>Ответ StickS3: {pairing ? (pairing.ready ? 'получен' : 'ожидается') : 'нет данных'}</li>
                  <li>Enter на CardKB2: {pairing ? (pairing.device_confirm ? 'подтверждение получено' : 'ожидается') : 'нет данных'}</li>
                  <li>Подтверждение Studio: {pairing?.user_confirm ? 'получено сервером' : pairSent && seconds !== 0 ? 'отправлено, ждём ответа сервера' : pairing ? 'ожидается' : 'нет данных'}</li>
                </ul>
              </> : <p>Ожидаем восстановления USB или код сопряжения.</p>}
              <button onClick={confirm} disabled={!canPair}>Подтвердить сопряжение</button>
            </section>
          )}
          {fresh && snapshot?.cardkb2_probe === true && (
            <section className="pairing" aria-labelledby="cardkb2-title">
              <h3 id="cardkb2-title">Диагностика CardKB2</h3>
              <p className="muted">Разовый статус последнего чтения 0x5F. ACK не гарантирует доставку клавиши.</p>
              <button onClick={checkCardkb2} disabled={!canProbe}>Проверить CardKB2</button>
              <div role="status">
                {probe?.state === 'waiting' ? <p>Ожидаем ответ моста…</p> : probe && <>
                  <p>{cardkb2Labels[probe.state]} <time>{probe.at}</time></p>
                  {probe.state === 'error' && probe.detail && <>
                    <ul>
                      <li>Первая ошибка серии: {cardkb2ErrorLabels[probe.detail.first]}.</li>
                      <li>Последняя ошибка серии: {cardkb2ErrorLabels[probe.detail.last]}.</li>
                      <li>Смена задачи при первом чтении: {probe.detail.preempted ? 'да' : 'нет'}.</li>
                    </ul>
                    <p className="muted">Эти наблюдения не устанавливают причину сбоя.</p>
                  </>}
                  {(probe.state === 'ack' || probe.state === 'error') && probe.recovery && (
                    <p className="muted">
                      С запуска из RAM: попыток очистки шины — {probe.recovery.attempts},
                      из них с успешным следующим чтением — {probe.recovery.verified}.
                      Это не подтверждает доставку символа и не устанавливает причину сбоя.
                    </p>
                  )}
                </>}
              </div>
              {!canProbe && !probe && <p className="muted">Нужно сопряжение и отсутствие активной заявки.</p>}
            </section>
          )}
        </aside>
        <section className="panel requests" id="requests" aria-labelledby="requests-title">
          <h2 id="requests-title">Запросы S01</h2>
          <div className="history">
            {rows.length === 0 && <p className="muted">Здесь появятся тестовые запросы из Studio и отправленные строки с CardKB2.</p>}
            <ul aria-label="История запросов">
              {[...rows].reverse().map(item => (
                <li key={rowKey(item)}>
                  <button className="request" aria-pressed={row === item} onClick={() => setSelected(rowKey(item))}>
                    <span className="request-meta">{source(item)}{item.id !== undefined ? ` #${item.id}` : ''} · {item.at} · {labels[item.state]}{item.error ? ` (${item.error})` : ''}{item.sid !== sid ? (fresh ? ' · прошлый сеанс' : ' · устарело') : ''}</span>
                    <span className="request-text">{item.text ?? 'Текст не передан в снимке.'}</span>
                  </button>
                </li>
              ))}
            </ul>
          </div>
          <div className="composer">
            <label htmlFor="request">Текст тестового AI-запроса</label>
            <textarea id="request" rows={3} value={text} onChange={event => setText(event.target.value)} aria-invalid={!!text && !!validation} aria-describedby="draft-info" />
            <div className="composer-actions">
              <button onClick={submit} disabled={!paired || !!validation}>Отправить тестовый AI-запрос</button>
              <span className="muted" id="draft-info">{byteLength(text)} / {MAX_BYTES} байт{ text && validation ? ` · ${validation}` : ''}</span>
            </div>
            {!paired && <p className="muted">Отправка доступна после подключения WS и подтверждённого сопряжения USB.</p>}
            {(globalError || sendError) && <p role="alert" className="alert">{sendError ?? `Сервер отклонил действие: ${globalError}`}</p>}
          </div>
        </section>
        <aside className="panel task" id="task" aria-labelledby="task-title">
          <h2 id="task-title">Задание</h2>
          <p className="muted">Детерминированный ответ сервера. Studio не подтверждает доставку на LCD.</p>
          <div aria-live="polite">
            {row ? <>
              <p>{source(row)}{row.id !== undefined ? ` #${row.id}` : ' · ID ещё не получен'} · <code>{row.sid}</code></p>
              <p className="result">{labels[row.state]}{row.error ? ` (${row.error})` : ''}</p>
              <p className="muted">Последнее событие: {row.at}{!fresh || row.sid !== sid || snapshot?.usb !== 'paired' ? ' · исторические данные' : ''}</p>
              {row.state === 'unconfirmed' && <p>Автоповтора нет. При необходимости отправьте новый запрос вручную.</p>}
            </> : <p className="muted">Нет выбранного запроса.</p>}
          </div>
          <ol className="phases">{phases.map((state, index) => <li key={state} data-reached={index <= phase}>{labels[state]}</li>)}</ol>
        </aside>
        <section className="panel journal" id="journal" aria-labelledby="journal-title">
          <h2 id="journal-title">Журнал связи</h2>
          {logs.length === 0 ? <p className="muted">Ожидаем подключение к локальному серверу.</p> : (
            <ol aria-label="События связи">{[...logs].reverse().map(({ at, label }, index) => <li key={index}><time>{at}</time> {label}</li>)}</ol>
          )}
        </section>
      </main>
      {appsOpened && <div hidden={view !== 'apps'}><AppsPanel /></div>}
    </>
  )
}

createRoot(document.getElementById('root')!).render(<App />)
