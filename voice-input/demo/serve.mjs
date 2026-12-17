#!/usr/bin/env node
/**
 * Простой статический сервер для демо и локальной проверки модуля.
 * Запуск:  node demo/serve.mjs [port]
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
const port = Number(process.argv[2]) || 8080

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
    res.writeHead(200, { 'Content-Type': types[extname(path)] || 'application/octet-stream' })
    res.end(body)
  } catch {
    res.writeHead(404).end('Not found')
  }
})

server.listen(port, '0.0.0.0', () => {
  console.log(`JARVIS voice-input demo:  http://localhost:${port}/demo/`)
})
