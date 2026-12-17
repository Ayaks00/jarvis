/** Типы для voice-input.js (для TypeScript-проектов) */

export type VoiceInputState = 'idle' | 'listening' | 'processing' | 'error'

export interface VoiceInputResult {
  transcript: string
  interim: string
  isFinal: boolean
  confidence: number
}

export interface VoiceInputError {
  code: string
  message: string
}

export interface VoiceInputSupport {
  speechRecognition: boolean
  mediaRecorder: boolean
  getUserMedia: boolean
  supported: boolean
}

export interface VoiceInputOptions {
  lang?: string
  continuous?: boolean
  interimResults?: boolean
  maxAlternatives?: number
  whisperEndpoint?: string
  whisperApiKey?: string
  whisperModel?: string
  onResult?: (r: VoiceInputResult) => void
  onStateChange?: (state: VoiceInputState) => void
  onError?: (err: VoiceInputError) => void
  onStart?: () => void
  onEnd?: () => void
}

export declare class VoiceInput {
  constructor(options?: VoiceInputOptions)
  static isSupported(): VoiceInputSupport
  readonly isListening: boolean
  readonly mode: 'speech' | 'whisper' | null
  state: VoiceInputState
  transcript: string
  interim: string
  error: VoiceInputError | null
  lang: string
  start(): Promise<void>
  stop(): void
  toggle(): void
  reset(): void
  destroy(): void
}

export default VoiceInput
