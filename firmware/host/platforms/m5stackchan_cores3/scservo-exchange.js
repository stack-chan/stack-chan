const write = native('xs_scservo_exchange')

function exchange(id, raw, ms) {
  return write(id, raw, ms)
}

exchange.start = native('xs_scservo_start')
exchange.finish = native('xs_scservo_finish')
exchange.cancel = native('xs_scservo_cancel')

export default Object.freeze(exchange)
