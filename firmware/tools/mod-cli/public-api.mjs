import { existsSync, readdirSync, readFileSync, statSync } from 'node:fs'
import path from 'node:path'
import ts from 'typescript-syntax'

const hostInternal = (name) => name === 'http-server-service' || /^stackchan\/voice(?:\/|$)/.test(name)

export function checkImports(file, text, onRelativeImport = () => {}) {
  const source = ts.createSourceFile(file, text, ts.ScriptTarget.Latest, true)
  const diagnostics = []
  function report(specifier) {
    if (!ts.isStringLiteralLike(specifier)) return
    if (/^\.\.?\//.test(specifier.text)) onRelativeImport(specifier.text)
    if (!hostInternal(specifier.text)) return
    const { line } = source.getLineAndCharacterOfPosition(specifier.getStart())
    diagnostics.push(`${file}:${line + 1}: use context for HTTP and voice; ${specifier.text} is type-only in MODs`)
  }
  function visit(node) {
    if (ts.isImportDeclaration(node)) {
      const clause = node.importClause
      const bindings = clause?.namedBindings
      const typesOnly =
        clause?.isTypeOnly ||
        (!clause?.name &&
          bindings &&
          ts.isNamedImports(bindings) &&
          bindings.elements.length > 0 &&
          bindings.elements.every((item) => item.isTypeOnly))
      if (!typesOnly) report(node.moduleSpecifier)
    } else if (ts.isExportDeclaration(node) && node.moduleSpecifier) {
      const clause = node.exportClause
      const typesOnly =
        node.isTypeOnly ||
        (clause &&
          ts.isNamedExports(clause) &&
          clause.elements.length > 0 &&
          clause.elements.every((item) => item.isTypeOnly))
      if (!typesOnly) report(node.moduleSpecifier)
    } else if (
      ts.isImportEqualsDeclaration(node) &&
      !node.isTypeOnly &&
      ts.isExternalModuleReference(node.moduleReference)
    ) {
      if (node.moduleReference.expression) report(node.moduleReference.expression)
    } else if (
      ts.isCallExpression(node) &&
      (node.expression.kind === ts.SyntaxKind.ImportKeyword ||
        (ts.isIdentifier(node.expression) && node.expression.text === 'require') ||
        (ts.isPropertyAccessExpression(node.expression) && node.expression.name.text === 'importNow'))
    ) {
      if (node.arguments.length > 0) report(node.arguments[0])
    }
    ts.forEachChild(node, visit)
  }
  visit(source)
  return diagnostics
}

const extensions = ['.ts', '.js', '.tsx', '.jsx', '.mts', '.mjs', '.cts', '.cjs']

function isSource(file) {
  return extensions.includes(path.extname(file)) && !/\.d\.[cm]?ts$/.test(file)
}

export function checkProject(input) {
  const root = path.dirname(input)
  const scannedSources = new Set()
  const scannedManifests = new Set()

  function checkSource(file) {
    if (scannedSources.has(file) || !isSource(file) || !statSync(file, { throwIfNoEntry: false })?.isFile()) return
    scannedSources.add(file)
    const diagnostics = checkImports(path.relative(root, file), readFileSync(file, 'utf8'), (specifier) => {
      const source = path.resolve(path.dirname(file), specifier)
      if (isSource(source)) {
        if (existsSync(source)) checkSource(source)
        else if (source.endsWith('.js')) checkSource(`${source.slice(0, -3)}.ts`)
      } else {
        for (const extension of extensions) checkSource(source + extension)
      }
    })
    if (diagnostics.length) throw Error(diagnostics.join('\n'))
  }

  function checkManifest(file) {
    if (scannedManifests.has(file)) return
    scannedManifests.add(file)
    const directory = path.dirname(file)
    const { include = [], modules = {} } = JSON.parse(readFileSync(file, 'utf8'))
    for (const entry of [include].flat()) {
      if (typeof entry !== 'string' || entry.includes('$(')) continue
      const manifest = path.resolve(directory, entry)
      if (existsSync(manifest)) checkManifest(manifest)
    }
    for (const entry of Object.values(modules).flat()) {
      const source = typeof entry === 'string' ? entry : entry?.source
      if (typeof source !== 'string' || source.includes('$(')) continue
      const candidate = path.resolve(directory, source)
      const name = path.basename(candidate)
      const star = name.lastIndexOf('*')
      if (star >= 0) {
        const folder = path.dirname(candidate)
        if (!existsSync(folder)) continue
        for (const file of readdirSync(folder)) {
          if (!file.startsWith('.') && file.startsWith(name.slice(0, star))) checkSource(path.join(folder, file))
        }
      } else {
        checkSource(candidate)
        for (const extension of extensions) checkSource(candidate + extension)
      }
    }
  }

  checkManifest(input)
}
