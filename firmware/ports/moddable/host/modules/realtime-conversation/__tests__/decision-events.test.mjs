import assert from 'node:assert/strict'
import test from 'node:test'
import { toLiveDecisionEvent } from '../session.js'

test('only correlated transcript timing and completed choice decisions cross the public provider boundary', () => {
  assert.equal(toLiveDecisionEvent({ type: 'session.started', session: { id: 'not-for-mod' } }), undefined)
  assert.equal(toLiveDecisionEvent({ type: 'session.input_transcript.delta', event_id: 'in' }), undefined)
  assert.deepEqual(
    toLiveDecisionEvent({ type: 'session.input_transcript.delta', event_id: 'in', end_ms: 42, delta: 'not-for-mod' }),
    { type: 'session.input_transcript.delta', event_id: 'in', end_ms: 42 },
  )
  const expected = {
    type: 'decision.event',
    delegation_id: null,
    trigger_id: 'trigger',
    source_event_type: 'session.input_transcript.delta',
    source_event_id: 'in',
    event: {
      type: 'decision.completed',
      decision: { answers: [{ type: 'choice', name: 'expression', choice: 'happy' }] },
    },
  }
  const raw = structuredClone(expected)
  raw.event.decision.answers[0].extra = 'not-for-mod'
  raw.event.decision.answers.push({ type: 'choice', name: 'invalid', choice: 1 })
  assert.deepEqual(toLiveDecisionEvent(raw), expected)
  assert.equal(toLiveDecisionEvent({ ...raw, source_event_type: 'unknown' }), undefined)
  assert.equal(toLiveDecisionEvent({ ...raw, event: { ...raw.event, type: 'decision.failed' } }), undefined)
})
