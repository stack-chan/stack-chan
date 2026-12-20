import { useCallback, useEffect, useRef, useState } from 'react'

import {
  DEFAULT_PREFERENCES,
  isMuseCredential,
  isPreferenceKey,
  type PreferenceKey,
  type PreferenceValues,
} from '@/features/preferences/preference-model'
import { type OperationState } from '@/features/operations/operation-state'
import { toAppError } from '@/lib/errors/app-error'
import {
  BlePreferenceClient,
  type PreferenceClient,
  type PreferenceValue,
} from '@/services/preferences/ble-preference-client'

type ConnectionState = 'disconnected' | 'connecting' | 'connected' | 'disconnecting'
type ClientFactory = (onValue: (value: PreferenceValue) => void) => PreferenceClient

export function usePreferences(
  clientFactory: ClientFactory = (onValue) => new BlePreferenceClient({ deviceName: 'STK', onValue })
) {
  const [connection, setConnection] = useState<ConnectionState>('disconnected')
  const [values, setValues] = useState<PreferenceValues>(DEFAULT_PREFERENCES)
  const [readOnly, setReadOnly] = useState<Set<PreferenceKey>>(() => new Set())
  const [credentials, setCredentials] = useState<Set<PreferenceKey>>(() => new Set())
  const [operation, setOperation] = useState<OperationState>({ status: 'idle' })
  const currentValues = useRef<Partial<PreferenceValues>>({})
  const dirty = useRef(new Set<PreferenceKey>())
  const edits = useRef<Partial<PreferenceValues>>({})
  const sending = useRef<Partial<PreferenceValues> | null>(null)
  const readOnlyRef = useRef(new Set<PreferenceKey>())
  const valueHandler = useRef<(value: PreferenceValue) => void>(() => {})
  const client = useRef<PreferenceClient | undefined>(undefined)

  valueHandler.current = ({ prop, value, readOnly: isReadOnly = false }) => {
    if (!isPreferenceKey(prop)) return
    if (isMuseCredential(prop)) setCredentials((keys) => new Set(keys).add(prop))
    const normalized = isMuseCredential(prop) ? '' : String(value)
    currentValues.current[prop] = normalized
    const nextReadOnly = new Set(readOnlyRef.current)
    if (isReadOnly) {
      nextReadOnly.add(prop)
      dirty.current.delete(prop)
    } else {
      nextReadOnly.delete(prop)
    }
    readOnlyRef.current = nextReadOnly
    setReadOnly(nextReadOnly)
    if (!dirty.current.has(prop)) setValues((current) => ({ ...current, [prop]: normalized }))
  }

  if (!client.current) client.current = clientFactory((value) => valueHandler.current(value))

  const resetCredentials = useCallback(() => {
    setCredentials(new Set())
    for (const key of ['ai.geminiToken', 'muse_sdk.sdk_token'] as const) {
      dirty.current.delete(key)
      delete edits.current[key]
      delete currentValues.current[key]
    }
    setValues((previous) => ({ ...previous, 'ai.geminiToken': '', 'muse_sdk.sdk_token': '' }))
  }, [])

  useEffect(() => {
    const activeClient = client.current
    if (!activeClient) return
    activeClient.onDisconnected = () => {
      resetCredentials()
      setConnection('disconnected')
      setOperation({
        status: 'cancelled',
        message: '接続が切れました。保存されていない項目を確認してください。',
      })
      currentValues.current = {}
      dirty.current.clear()
      readOnlyRef.current = new Set()
      setReadOnly(new Set())
    }
    return () => {
      activeClient.onDisconnected = undefined
      if (activeClient.isConnected()) activeClient.disconnect().catch(() => {})
    }
  }, [resetCredentials])

  const connect = useCallback(async () => {
    const activeClient = client.current
    if (!activeClient) return
    resetCredentials()
    setConnection('connecting')
    setOperation({ status: 'pending', message: 'BLEデバイスを検索しています' })
    try {
      await activeClient.connect()
      setConnection('connected')
      setOperation({ status: 'success', result: undefined, message: 'ｽﾀｯｸﾁｬﾝへ接続しました' })
    } catch (error) {
      setConnection('disconnected')
      setOperation({ status: 'error', error: toAppError(error, 'ble-connect') })
    }
  }, [resetCredentials])

  const disconnect = useCallback(async () => {
    const activeClient = client.current
    if (!activeClient) return
    setConnection('disconnecting')
    try {
      await activeClient.disconnect()
      resetCredentials()
      setConnection('disconnected')
      setOperation({ status: 'cancelled', message: 'BLE接続を切断しました' })
    } catch (error) {
      setConnection(activeClient.isConnected() ? 'connected' : 'disconnected')
      setOperation({ status: 'error', error: toAppError(error, 'ble-disconnect') })
    }
  }, [resetCredentials])

  const update = useCallback((key: PreferenceKey, value: string) => {
    if (readOnlyRef.current.has(key)) return
    edits.current[key] = value
    if (!(sending.current && key in sending.current) && currentValues.current[key] === value) dirty.current.delete(key)
    else dirty.current.add(key)
    setValues((current) => ({ ...current, [key]: value }))
  }, [])

  const savePayload = useCallback(async (payload: Partial<PreferenceValues>, successMessage: string) => {
    const activeClient = client.current
    if (!activeClient?.isConnected() || sending.current) return
    const entries = Object.entries(payload).filter(([key]) => !readOnlyRef.current.has(key as PreferenceKey))
    if (entries.length === 0) {
      setOperation({ status: 'cancelled', message: '変更する項目がありません。' })
      return
    }
    const batch = Object.fromEntries(entries)
    sending.current = batch
    setOperation({ status: 'pending', message: '設定を保存しています' })
    try {
      await activeClient.send({ _batch: batch })
      for (const [key, value] of entries) {
        const preferenceKey = key as PreferenceKey
        if (isMuseCredential(key)) {
          if (edits.current[preferenceKey]?.trim() === value) {
            delete edits.current[preferenceKey]
            dirty.current.delete(preferenceKey)
            setValues((previous) => ({ ...previous, [preferenceKey]: '' }))
          }
          continue
        }
        currentValues.current[preferenceKey] = value
        if (edits.current[preferenceKey] === value || readOnlyRef.current.has(preferenceKey)) {
          dirty.current.delete(preferenceKey)
        } else {
          dirty.current.add(preferenceKey)
        }
      }
      setOperation({ status: 'success', result: undefined, message: successMessage })
    } catch (error) {
      for (const [key] of entries) {
        const preferenceKey = key as PreferenceKey
        if (
          !readOnlyRef.current.has(preferenceKey) &&
          edits.current[preferenceKey] !== currentValues.current[preferenceKey]
        ) {
          dirty.current.add(preferenceKey)
        } else {
          dirty.current.delete(preferenceKey)
        }
      }
      setOperation({ status: 'error', error: toAppError(error, 'preference-save') })
    } finally {
      sending.current = null
    }
  }, [])

  const save = useCallback(() => {
    const payload: Partial<PreferenceValues> = {}
    for (const key of dirty.current) {
      if (!readOnlyRef.current.has(key) && currentValues.current[key] !== values[key]) {
        if (isMuseCredential(key)) {
          if (credentials.has(key) && values[key].trim()) payload[key] = values[key].trim()
        } else payload[key] = values[key]
      }
    }
    return savePayload(payload, '設定を送信しました。')
  }, [credentials, savePayload, values])

  const clearWifi = useCallback(async () => {
    if (!client.current?.isConnected()) {
      setOperation({ status: 'cancelled', message: '接続が切れているため、Wi-Fi設定を消去できません。' })
      return
    }
    edits.current['wifi.ssid'] = ''
    edits.current['wifi.password'] = ''
    dirty.current.add('wifi.ssid')
    dirty.current.add('wifi.password')
    setValues((current) => ({ ...current, 'wifi.ssid': '', 'wifi.password': '' }))
    await savePayload(
      { 'wifi.ssid': '', 'wifi.password': '' },
      'Wi-Fi設定を消去しました。再起動後はオフラインになります。'
    )
  }, [savePayload])

  return {
    connection,
    connected: connection === 'connected',
    busy: connection === 'connecting' || connection === 'disconnecting' || operation.status === 'pending',
    values,
    readOnly,
    credentials,
    operation,
    connect,
    disconnect,
    update,
    save,
    clearWifi,
  }
}
