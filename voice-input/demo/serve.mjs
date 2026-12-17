#!/usr/bin/env node
/**
 * Простой статический сервер для демо и локальной проверки модуля.
 *
 * Запуск:
 *   node demo/serve.mjs          # порт 8080 (если занят — возьмёт следующий свободный)
 *   node demo/serve.mjs 3000     # свой порт
 *   HOST=127.0.0.1 node demo/serve.mjs   # слушать только localhost
 *
 * Затем откройте  http://localhost:8080/demo/
 *
 * Внимание: для доступа к микрофону браузер требует безопасный контекст
 * (https или http://localhost). Через IP-адрес/домен без HTTPS микрофон
 * может не работать.
 */
import http from 'node:http'
import { readFile } from 'node:fs/promises'
import { extname, join, normalize } from 'node:path'
import { fileURLToPath } from 'node:url'

const __dirname = fileURLToPath(new URL('.', import.meta.url))
const root = normalize(join(__dirname, '..'))
const preferredPort = Number(process.argv[2]) || 8080
// undefined → Node слушает dual-stack (:: с поддержкой IPv4), поэтому
// работают и 127.0.0.1, и ::1 (localhost на многих Linux резолвится в ::1).
const host = process.env.HOST || undefined

const types = {
  '.html': 'text/html; charset=utf-8',
  '.js': 'text/javascript; charset=utf-8',
  '.mjs': 'text/javascript; charset=utf-8',
  '.jsx': 'text/javascript; charset=utf-8',
  '.css': 'text/css; charset=utf-8',
  '.json': 'application/json; charset=utf-8',
  '.md': 'text/markdown; charset=utf-8',
  '.png': 'image/png',
  '.svg': 'image/svg+xml',
  '.ico': 'image/x-icon',
  '.webm': 'audio/webm',
  '.ogg': 'audio/ogg',
}

const server = http.createServer(async (req, res) => {
  try {
    const url = decodeURIComponent(new URL(req.url, 'http://x').pathname)
    const isDemoRoot = url === '/' || url === '/demo' || url === '/demo/'
    let path = normalize(join(root, isDemoRoot ? '/demo/index.html' : url))
    if (!path.startsWith(root)) {
      res.writeHead(403).end('Forbidden')
      return
    }
    const body = await readFile(path)
    res.writeHead(200, {
      'Content-Type': types[extname(path)] || 'application/octet-stream',
      'Cache-Control': 'no-cache',
    })
    res.end(body)
  } catch {
    res.writeHead(404).end('Not found')
  }
})

function tryListen(port) {
  return new Promise((resolve, reject) => {
    const onListening = () => {
      server.removeListener('error', onError)
      resolve(port)
    }
    const onError = (err) => {
      server.removeListener('listening', onListening)
      reject(err)
    }
    server.once('listening', onListening)
    server.once('error', onError)
    server.listen(port, host)
  })
}

async function main() {
  let chosen = null
  for (let p = preferredPort; p < preferredPort + 10; p++) {
    try {
      chosen = await tryListen(p)
      break
    } catch (e) {
      if (e.code === 'EADDRINUSE') {
        console.log(`· порт ${p} занят — пробую ${p + 1}…`)
        continue
      }
      throw e
    }
  }
  if (chosen === null) {
    console.error(`✖ не удалось занять порт с ${preferredPort} по ${preferredPort + 9}`)
    process.exit(1)
  }
  const shown = host || (chosen ? 'localhost' : 'localhost')
  console.log(`\n  JARVIS voice-input · демо запущено\n`)
  console.log(`  → http://localhost:${chosen}/demo/`)
  console.log(`  → http://127.0.0.1:${chosen}/demo/\n`)
  console.log(`  Остановка: Ctrl+C\n`)
}

main().catch((e) => {
  console.error(e)
  process.exit(1)
})
