import { useEffect, useReducer, useRef } from 'react'
import { CARDKB2_TIMEOUT_MS, initialModel, probeSid, reduce } from './model.ts'
import { parseIncoming, wsUrl } from './protocol.ts'
import type { Outgoing } from './protocol.ts'

export const now = () => new Date().toLocaleTimeString('ru-RU')

export function useConnection() {
  const [model, dispatch] = useReducer(reduce, initialModel)
  const socket = useRef<WebSocket | null>(null)

  useEffect(() => {
    let active = true
    let retry: ReturnType<typeof setTimeout>
    let attempt = 0
    function connect() {
      if (!active) return
      dispatch({ type: 'ws', state: 'connecting', at: now() })
      const ws = new WebSocket(wsUrl(window.location))
      socket.current = ws
      const current = () => active && socket.current === ws
      ws.onopen = () => {
        if (current()) dispatch({ type: 'ws', state: 'open', at: now() })
      }
      ws.onmessage = ({ data }) => {
        if (!current()) return
        const receivedAt = performance.now()
        const message = parseIncoming(data)
        if (message?.type === 'snapshot') attempt = 0
        dispatch(message ? { type: 'incoming', message, receivedAt, at: now() } : { type: 'invalid', at: now() })
      }
      ws.onerror = () => { if (current()) ws.close() }
      ws.onclose = () => {
        if (!current()) return
        socket.current = null
        dispatch({ type: 'ws', state: 'closed', at: now() })
        retry = setTimeout(connect, Math.min(8000, 500 * 2 ** Math.min(attempt++, 4)))
      }
    }
    connect()
    return () => {
      active = false
      clearTimeout(retry)
      socket.current?.close()
      socket.current = null
    }
  }, [])

  const deadline = model.probe?.state === 'waiting' ? model.probe.deadline : undefined
  useEffect(() => {
    if (deadline === undefined) return
    const timer = setTimeout(() => dispatch({ type: 'probe.timeout', deadline, at: now() }),
      Math.max(0, Math.ceil(deadline - performance.now())))
    return () => clearTimeout(timer)
  }, [deadline])

  function send(message: Outgoing) {
    const ws = socket.current
    if (!ws || ws.readyState !== WebSocket.OPEN) return false
    try { ws.send(JSON.stringify(message)); return true } catch { return false }
  }

  function checkCardkb2() {
    const sid = probeSid(model)
    if (!sid) return
    const deadline = performance.now() + CARDKB2_TIMEOUT_MS
    if (send({ v: 1, type: 'cardkb2.probe', sid })) dispatch({ type: 'probe.sent', sid, deadline, at: now() })
    else dispatch({ type: 'probe.failed', sid, at: now() })
  }

  return { model, dispatch, send, checkCardkb2 }
}
