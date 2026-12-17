/**
 * VoiceInput.jsx — React-компонент + хук голосового ввода
 * ----------------------------------------------------------
 * Зависимостей нет, кроме react. Ядро — voice-input.js.
 *
 * Использование:
 *   import { VoiceInput } from './VoiceInput.jsx'
 *   <VoiceInput lang="ru-RU" onResult={(r) => console.log(r.transcript)} />
 *
 * Или только хук:
 *   const { transcript, isListening, toggle } = useVoiceInput({ lang: 'ru-RU' })
 */

import { useCallback, useEffect, useRef, useState } from 'react'
import { VoiceInput as VoiceInputCore } from './voice-input.js'
import './voice-input.css'

export function useVoiceInput(options = {}) {
  const [transcript, setTranscript] = useState('')
  const [interim, setInterim] = useState('')
  const [state, setState] = useState('idle') // idle | listening | processing | error
  const [error, setError] = useState(null)
  const [supported] = useState(() => VoiceInputCore.isSupported())
  const coreRef = useRef(null)
  const optionsRef = useRef(options)
  optionsRef.current = options

  useEffect(() => {
    const core = new VoiceInputCore({
      lang: optionsRef.current.lang || 'ru-RU',
      continuous: optionsRef.current.continuous,
      interimResults: optionsRef.current.interimResults,
      whisperEndpoint: optionsRef.current.whisperEndpoint,
      whisperApiKey: optionsRef.current.whisperApiKey,
      onResult: (r) => {
        setTranscript(r.transcript)
        setInterim(r.interim)
        optionsRef.current.onResult?.(r)
      },
      onStateChange: (s) => {
        setState(s)
        optionsRef.current.onStateChange?.(s)
      },
      onError: (e) => {
        setError(e)
        optionsRef.current.onError?.(e)
      },
    })
    coreRef.current = core
    return () => core.destroy()
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [])

  // Обновляем язык на лету
  useEffect(() => {
    if (coreRef.current && options.lang) coreRef.current.lang = options.lang
  }, [options.lang])

  const start = useCallback(() => coreRef.current?.start(), [])
  const stop = useCallback(() => coreRef.current?.stop(), [])
  const toggle = useCallback(() => coreRef.current?.toggle(), [])
  const reset = useCallback(() => {
    coreRef.current?.reset()
    setTranscript('')
    setInterim('')
    setError(null)
  }, [])

  return {
    transcript,
    interim,
    state,
    isListening: state === 'listening' || state === 'processing',
    isSupported: supported.supported,
    supportDetails: supported,
    error,
    start,
    stop,
    toggle,
    reset,
  }
}

const MicIcon = () => (
  <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
    <path d="M12 2a3 3 0 0 0-3 3v7a3 3 0 0 0 6 0V5a3 3 0 0 0-3-3Z" />
    <path d="M19 10v2a7 7 0 0 1-14 0v-2" />
    <line x1="12" x2="12" y1="19" y2="22" />
  </svg>
)

export function VoiceInput({
  lang = 'ru-RU',
  continuous = true,
  interimResults = true,
  whisperEndpoint,
  whisperApiKey,
  placeholder = 'Нажмите на микрофон и говорите…',
  showWave = true,
  showActions = true,
  onResult,
  onError,
  onStateChange,
  className = '',
}) {
  const {
    transcript,
    interim,
    state,
    isListening,
    isSupported,
    error,
    toggle,
    reset,
  } = useVoiceInput({ lang, continuous, interimResults, whisperEndpoint, whisperApiKey, onResult, onError, onStateChange })

  const [copied, setCopied] = useState(false)

  const copy = useCallback(async () => {
    try {
      await navigator.clipboard.writeText(transcript)
      setCopied(true)
      setTimeout(() => setCopied(false), 1500)
    } catch {
      /* clipboard недоступен */
    }
  }, [transcript])

  const statusText =
    state === 'listening'
      ? 'Слушаю… говорите'
      : state === 'processing'
        ? 'Распознаю…'
        : state === 'error'
          ? 'Ошибка'
          : 'Готово к работе'

  return (
    <div className={`vi-wrap ${className}`}>
      <div className="vi-row">
        <button
          type="button"
          className={`vi-mic ${isListening ? 'is-listening' : ''} ${state === 'processing' ? 'is-processing' : ''}`}
          onClick={toggle}
          disabled={!isSupported}
          aria-pressed={isListening}
          aria-label={isListening ? 'Остановить голосовой ввод' : 'Начать голосовой ввод'}
          title={isListening ? 'Остановить' : 'Говорить'}
        >
          <MicIcon />
        </button>

        <div className="vi-status" role="status" aria-live="polite">
          <span className={`vi-dot ${state}`} />
          <span>{statusText}</span>
          {showWave && (
            <span className={`vi-wave ${state === 'listening' ? 'is-listening' : ''}`} aria-hidden="true">
              <span /><span /><span /><span /><span /><span /><span />
            </span>
          )}
        </div>
      </div>

      <div className="vi-transcript" data-placeholder={placeholder} aria-live="polite">
        {transcript}
        {interim && <span className="vi-interim">{interim ? ` ${interim}` : ''}</span>}
      </div>

      {error && <div className="vi-error" role="alert">{error.message}</div>}

      {!isSupported && (
        <div className="vi-error" role="alert">
          Голосовой ввод не поддерживается этим браузером. Используйте Chrome, Edge или Safari.
          Либо подключите Whisper-сервер через whisperEndpoint.
        </div>
      )}

      {showActions && (
        <div className="vi-actions">
          <button type="button" className="vi-btn" onClick={copy} disabled={!transcript}>
            {copied ? 'Скопировано ✓' : 'Копировать'}
          </button>
          <button type="button" className="vi-btn" onClick={reset} disabled={!transcript && !interim}>
            Очистить
          </button>
        </div>
      )}
    </div>
  )
}

export default VoiceInput
