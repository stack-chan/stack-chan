declare module 'hmac' {
  export default class HMAC {
    constructor(digest: { process(input: ArrayBuffer): ArrayBuffer }, key: ArrayBuffer)
    process(input: ArrayBuffer): ArrayBuffer
  }
}

declare module 'ecp' {
  export default class ECPoint {
    constructor(x: bigint, y: bigint)
    readonly X: bigint
  }
}

declare module 'ec' {
  export default class EC {
    constructor(a: bigint, b: bigint, modulus: bigint)
    mul(point: import('ecp').default, scalar: bigint): import('ecp').default
  }
}
