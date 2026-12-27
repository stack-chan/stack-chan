import type { JsonValue } from 'local-peer-types'
import type { Result } from 'stackchan-result'
import type { ModOperationError } from './mod-operation-error.js'

export interface HttpServerRequest {
  readonly method: string
  readonly path: string
  readonly url: string
  header(key: string): string | undefined
  query(): Record<string, string>
  query(key: string): string | null
  text(): Promise<string | undefined>
  json(): Promise<unknown>
  formData(): Promise<Record<string, string>>
}

export interface HttpServerContext {
  readonly req: HttpServerRequest
  status(status: number): void
  header(key: string, value: string): void
  text(text: string, status?: number): Response
  json(value: JsonValue, status?: number): Response
}

export class Response {
  constructor(body: string | ArrayBuffer, options?: { status?: number; headers?: Record<string, string> })
  readonly body: ArrayBuffer | undefined
  readonly status: number
  arrayBuffer(): Promise<ArrayBuffer | undefined>
  text(): Promise<string | undefined>
  json(): Promise<unknown>
}

export type HttpServerHandler = (context: HttpServerContext) => Response | Promise<Response>

export type HttpServerOptions = { port?: number; maxRequestBodyBytes?: number; onNotFound?: HttpServerHandler }

export type HttpRoute = Readonly<{
  method: 'GET' | 'POST' | 'PUT' | 'PATCH' | 'DELETE'
  path: string
  handle: HttpServerHandler
}>

export type HttpServerCreateOptions = Readonly<HttpServerOptions & { routes: readonly HttpRoute[] }>
export type HttpServer = {
  start(): Result<HttpListener, ModOperationError>
}

export type HttpListener = {
  readonly port: number
  close(): Result<void, ModOperationError>
  [Symbol.dispose](): void
}

export class HttpServerService {
  constructor(options?: HttpServerOptions)
  readonly port: number
  get(path: string, handler: HttpServerHandler): void
  post(path: string, handler: HttpServerHandler): void
  put(path: string, handler: HttpServerHandler): void
  patch(path: string, handler: HttpServerHandler): void
  delete(path: string, handler: HttpServerHandler): void
  close(): void
}
