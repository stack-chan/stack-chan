import { existsSync, readdirSync, readFileSync, statSync } from 'node:fs'
import path from 'node:path'
import ts from 'typescript-syntax'

const hostInternal = (name) => name === 'http-server-service' || name === 'realtimeConversation/audioCall' || /^stackchan\/voice(?:\/|$)/.test(name)
const resourceMethods = new Set([
  'camera.open', 'audio.media.open', 'connectivity.localPeer.open', 'connectivity.audioCall.listen',
  'motion.acquireTorque', 'audio.record', 'scene.create',
])

function unwrap(expression) {
  while (expression && (ts.isParenthesizedExpression(expression) || ts.isAwaitExpression(expression)
    || ts.isNonNullExpression(expression) || ts.isAsExpression(expression) || ts.isSatisfiesExpression(expression))) {
    expression = expression.expression
  }
  return expression
}

function callTarget(expression) {
  const call = unwrap(expression)
  if (call && ts.isCallExpression(call)) return call.expression
}

function member(object, name) {
  if (!object || !ts.isObjectLiteralExpression(object)) return
  return object.properties.find((property) => property.name
    && (ts.isIdentifier(property.name) || ts.isStringLiteral(property.name)) && property.name.text === name)
}

function memberValue(property) {
  if (property && ts.isPropertyAssignment(property)) return property.initializer
  if (property && ts.isShorthandPropertyAssignment(property)) return property.name
  return property
}

export function checkImports(file, text, onRelativeImport = () => {}) {
  const source = ts.createSourceFile(file, text, ts.ScriptTarget.Latest, true)
  const diagnostics = []
  let checker
  const writes = new Map()
  const functionCalls = []
  const contextParameters = new Map()

  function declaration(node) {
    checker ??= ts.createProgram([file], { noLib: true, noResolve: true, allowJs: true, types: [] }, {
      ...ts.createCompilerHost({}),
      getSourceFile: (name) => name === source.fileName ? source : undefined,
    }).getTypeChecker()
    const symbol = ts.isShorthandPropertyAssignment(node.parent) && node.parent.name === node
      ? checker.getShorthandAssignmentValueSymbol(node.parent)
      : checker.getSymbolAtLocation(node)
    return symbol?.valueDeclaration
  }

  function resolveValue(node) {
    const seen = new Set()
    node = unwrap(node)
    while (node && ts.isIdentifier(node)) {
      const binding = declaration(node)
      if (!binding || seen.has(binding)) return
      if (!ts.isVariableDeclaration(binding)) return binding
      seen.add(binding)
      node = unwrap(binding.initializer)
    }
    return node
  }

  function propertyOrigin(base, name) {
    if (!base) return
    if (base.path === null) return name === 'context' ? { ...base, path: '' } : undefined
    return { ...base, path: base.path ? `${base.path}.${name}` : name }
  }

  function bindingOrigin(binding, seen) {
    if (!binding || seen.has(binding)) return
    seen.add(binding)
    if (contextParameters.has(binding)) return { root: binding, path: contextParameters.get(binding) }
    if (ts.isVariableDeclaration(binding)) return origin(binding.initializer, seen)
    if (ts.isBindingElement(binding) && ts.isObjectBindingPattern(binding.parent) && !binding.dotDotDotToken) {
      const name = binding.propertyName ?? binding.name
      if (ts.isIdentifier(name) || ts.isStringLiteral(name)) {
        return propertyOrigin(bindingOrigin(binding.parent.parent, seen), name.text)
      }
    }
  }

  const contains = (outer, inner) => outer.pos <= inner.pos && inner.end <= outer.end

  function enclosingFunction(node) {
    for (let parent = node.parent; parent; parent = parent.parent) {
      if (ts.isFunctionLike(parent)) return parent
    }
    return source
  }

  function mayExitBeforeAssignment(statement) {
    function exits(node) {
      if (ts.isFunctionLike(node)) return false
      if (ts.isReturnStatement(node) || ts.isThrowStatement(node)) return true
      if (ts.isBreakStatement(node)) {
        for (let target = node.parent; target && contains(statement, target); target = target.parent) {
          if (node.label) {
            if (ts.isLabeledStatement(target) && target.label.text === node.label.text) return false
          } else if (ts.isIterationStatement(target, false) || ts.isSwitchStatement(target)) {
            return false
          }
        }
        return true
      }
      return ts.forEachChild(node, exits)
    }
    return exits(statement)
  }

  function assignmentOrigin(assignment, binding, use, seen, branchEnd) {
    if (!ts.isBinaryExpression(assignment) ||
      assignment.operatorToken.kind !== ts.SyntaxKind.EqualsToken ||
      !ts.isIdentifier(unwrap(assignment.left))) return
    const assigned = origin(assignment.right, new Set(seen))
    if (assigned?.path !== 'capture()' && assigned?.path !== 'capture().value') return
    const assignedCapture = assigned.capture === unwrap(assignment.right)

    let statement = assignment
    while (ts.isParenthesizedExpression(statement.parent)) statement = statement.parent
    if (!ts.isExpressionStatement(statement.parent)) return
    statement = statement.parent

    for (let parent = statement.parent; parent; parent = parent.parent) {
      if (statement === branchEnd) return assigned
      if (ts.isBlock(parent) || ts.isSourceFile(parent)) {
        if (!branchEnd && contains(parent, use)) return assigned
        for (const earlier of parent.statements) {
          if (earlier === statement) break
          if (mayExitBeforeAssignment(earlier)) return
        }
      } else if (ts.isIfStatement(parent) && parent.elseStatement && !contains(parent, use)) {
        const otherBranch = parent.thenStatement === statement ? parent.elseStatement : parent.thenStatement
        const otherWrite = writes.get(binding)?.findLast(
          (write) => contains(otherBranch, write) && enclosingFunction(write) === enclosingFunction(assignment),
        )
        const other = otherWrite && assignmentOrigin(otherWrite, binding, use, seen, otherBranch)
        if (other?.capture !== assigned.capture || other?.path !== assigned.path) return
      } else if (
        !ts.isLabeledStatement(parent) &&
        !(assignedCapture && ts.isIterationStatement(parent, false) && parent.statement === statement)
      ) {
        return
      }
      statement = parent
    }
  }

  function origin(expression, seen = new Set()) {
    const node = unwrap(expression)
    if (!node) return
    if (ts.isIdentifier(node)) {
      const binding = declaration(node)
      const write = writes.get(binding)?.findLast(
        (assignment) => assignment.end <= node.getStart() && contains(enclosingFunction(assignment), node),
      )
      if (write && write.getStart() >= binding.end) {
        const assigned = assignmentOrigin(write, binding, node, seen)
        if (assigned) return assigned
        const initial = bindingOrigin(binding, seen)
        return initial?.capture ? undefined : initial
      }
      return bindingOrigin(binding, seen)
    }
    if (ts.isPropertyAccessExpression(node)) return propertyOrigin(origin(node.expression, seen), node.name.text)
    const target = callTarget(node)
    if (!target) return
    const called = origin(target, seen)
    if (called?.path === 'camera.open') return { ...called, path: 'camera.open()' }
    if (called?.path === 'camera.open().value.capture') return { ...called, path: 'capture()', capture: node }
  }

  function diagnose(node, message) {
    const { line } = source.getLineAndCharacterOfPosition(node.getStart())
    diagnostics.push(`${file}:${line + 1}: ${message}`)
  }

  function checkMiniApps(setup) {
    const context = setup.parameters[0]
    if (!context || !setup.body) return
    function capturesContext(node) {
      if (ts.isTypeNode(node)) return false
      if (ts.isIdentifier(node) && origin(node)?.root === context) return true
      return ts.forEachChild(node, capturesContext)
    }
    function visitSetup(node) {
      if (ts.isCallExpression(node) && origin(node.expression)?.path === 'ui.miniApps.register') {
        const value = resolveValue(node.arguments[0])
        const create = resolveValue(memberValue(member(value, 'create'))) ?? value
        if (create && ts.isFunctionLike(create)) {
          if (create.parameters[0]) contextParameters.set(create.parameters[0], null)
          if (ts.forEachChild(create, capturesContext)) {
            diagnose(create, 'mini-app create() must use its own ({ context }) parameter instead of capturing the outer MOD context')
          }
        }
      }
      ts.forEachChild(node, visitSetup)
    }
    visitSetup(setup.body)
  }

  function discoverContexts(node) {
    if (ts.isCallExpression(node) && ts.isIdentifier(node.expression) && node.expression.text === 'defineMod') {
      const setup = resolveValue(memberValue(member(resolveValue(node.arguments[0]), 'setup')))
      if (setup && ts.isFunctionLike(setup) && setup.parameters[0]) {
        contextParameters.set(setup.parameters[0], '')
        checkMiniApps(setup)
      }
    }
    ts.forEachChild(node, discoverContexts)
  }

  function checkFrame(capture) {
    const captured = origin(capture)
    if (captured?.path !== 'capture()') return

    function isFrame(expression) {
      const value = origin(expression)
      return value?.path === 'capture().value' && value.capture === capture
    }
    function comparesAbsentFrame(expression, literal, equal, strict) {
      const value = origin(expression)
      if (value?.capture !== capture) return false
      const other = unwrap(literal)
      if (value.path === 'capture().ok') {
        return other.kind === (equal ? ts.SyntaxKind.FalseKeyword : ts.SyntaxKind.TrueKeyword)
      }
      return value.path === 'capture().value' && equal &&
        ((!strict && other.kind === ts.SyntaxKind.NullKeyword) ||
          (ts.isIdentifier(other) && other.text === 'undefined' && !declaration(other)))
    }
    function hasNoFrame(condition, branch) {
      const node = unwrap(condition)
      if (ts.isPrefixUnaryExpression(node) && node.operator === ts.SyntaxKind.ExclamationToken) {
        return hasNoFrame(node.operand, !branch)
      }
      if (ts.isBinaryExpression(node)) {
        const operator = node.operatorToken.kind
        if (operator === ts.SyntaxKind.BarBarToken || operator === ts.SyntaxKind.AmpersandAmpersandToken) {
          const left = hasNoFrame(node.left, branch)
          const right = hasNoFrame(node.right, branch)
          return branch === (operator === ts.SyntaxKind.BarBarToken) ? left && right : left || right
        }
        const equals = operator === ts.SyntaxKind.EqualsEqualsToken || operator === ts.SyntaxKind.EqualsEqualsEqualsToken
        const differs = operator === ts.SyntaxKind.ExclamationEqualsToken ||
          operator === ts.SyntaxKind.ExclamationEqualsEqualsToken
        if (equals || differs) {
          const strict = operator === ts.SyntaxKind.EqualsEqualsEqualsToken ||
            operator === ts.SyntaxKind.ExclamationEqualsEqualsToken
          return comparesAbsentFrame(node.left, node.right, branch === equals, strict) ||
            comparesAbsentFrame(node.right, node.left, branch === equals, strict)
        }
      }
      const value = origin(node)
      return !branch && value?.capture === capture && ['capture().ok', 'capture().value'].includes(value.path)
    }

    function isRelease(expression) {
      const call = unwrap(expression)
      if (!call || !ts.isCallExpression(call)) return false
      const target = unwrap(call.expression)
      const closes = ts.isPropertyAccessExpression(target) && target.name.text === 'close'
      const disposes =
        ts.isElementAccessExpression(target) &&
        ts.isPropertyAccessExpression(target.argumentExpression) &&
        ts.isIdentifier(target.argumentExpression.expression) &&
        target.argumentExpression.expression.text === 'Symbol' &&
        target.argumentExpression.name.text === 'dispose'
      return (closes || disposes) && isFrame(target.expression)
    }

    let scope = capture
    let loop
    while (scope.parent && !ts.isFunctionLike(scope)) {
      if (ts.isIterationStatement(scope.parent, false) && scope.parent.statement === scope) {
        loop = scope.parent
        break
      }
      scope = scope.parent
    }
    if (loop) {
      let assigned = capture
      while (assigned.parent && unwrap(assigned.parent) === capture) assigned = assigned.parent
      const assignment = assigned.parent
      if (assignment && ts.isBinaryExpression(assignment) && assignment.right === assigned &&
        ts.isIdentifier(unwrap(assignment.left))) {
        const binding = declaration(unwrap(assignment.left))
        if (binding && binding.end <= loop.getStart()) {
          scope = loop
          while (scope.parent && !ts.isFunctionLike(scope) && !ts.isIterationStatement(scope.parent, false)) {
            scope = scope.parent
          }
        }
      }
    }
    const body = ts.isFunctionLike(scope) ? scope.body : scope

    function exitsIteration(node) {
      if (!loop || !(ts.isBreakStatement(node) || ts.isContinueStatement(node))) return false
      for (let target = node.parent; target && !ts.isFunctionLike(target); target = target.parent) {
        if (target === loop) return true
        if (node.label) {
          if (ts.isLabeledStatement(target) && target.label.text === node.label.text) return false
        } else if (ts.isIterationStatement(target, false) || (ts.isBreakStatement(node) && ts.isSwitchStatement(target))) {
          return false
        }
      }
      return false
    }

    function hasExit(node) {
      if (ts.isFunctionLike(node)) return false
      if (ts.isReturnStatement(node) || ts.isThrowStatement(node) || exitsIteration(node)) return true
      return ts.forEachChild(node, hasExit)
    }

    const frameStart = capture.getStart()
    function releasesFrame(statement, onNext, onReturn, onThrow, onBreak = false, onContinue = false) {
      if (!statement || statement.end <= frameStart) return onNext
      if (ts.isBlock(statement) || ts.isSourceFile(statement)) {
        return statement.statements.reduceRight(
          (next, child) => releasesFrame(child, next, onReturn, onThrow, onBreak, onContinue),
          onNext,
        )
      }
      if (ts.isLabeledStatement(statement) && ts.isIterationStatement(statement, true)) {
        return releasesFrame(statement.statement, onNext, onReturn, onThrow, onBreak, onContinue)
      }
      if (statement === loop) {
        return releasesFrame(loop.statement, false, onReturn, onThrow, onNext)
      }
      if (ts.isIfStatement(statement)) {
        if (statement.thenStatement.end > frameStart && statement.thenStatement.getStart() <= frameStart) {
          return releasesFrame(statement.thenStatement, onNext, onReturn, onThrow, onBreak, onContinue)
        }
        if (statement.elseStatement?.end > frameStart && statement.elseStatement.getStart() <= frameStart) {
          return releasesFrame(statement.elseStatement, onNext, onReturn, onThrow, onBreak, onContinue)
        }
        return (hasNoFrame(statement.expression, true) ||
          releasesFrame(statement.thenStatement, onNext, onReturn, onThrow, onBreak, onContinue)) &&
          (hasNoFrame(statement.expression, false) ||
            releasesFrame(statement.elseStatement, onNext, onReturn, onThrow, onBreak, onContinue))
      }
      if (ts.isTryStatement(statement)) {
        const throughFinally = (continuation) =>
          releasesFrame(statement.finallyBlock, continuation, onReturn, onThrow, onBreak, onContinue)
        const next = throughFinally(onNext)
        const returned = throughFinally(onReturn)
        const thrown = throughFinally(onThrow)
        const broken = throughFinally(onBreak)
        const continued = throughFinally(onContinue)
        const caught = statement.catchClause
          ? releasesFrame(statement.catchClause.block, next, returned, thrown, broken, continued)
          : thrown
        return releasesFrame(statement.tryBlock, next, returned, caught, broken, continued)
      }
      if (ts.isReturnStatement(statement)) return transfersFrame(statement.expression) || onReturn
      if (ts.isThrowStatement(statement)) return onThrow
      if (exitsIteration(statement)) {
        if (ts.isContinueStatement(statement)) return onContinue
        if (!statement.label) return onBreak
        for (let target = loop.parent; ts.isLabeledStatement(target); target = target.parent) {
          if (target.label.text === statement.label.text) return onBreak
        }
        return false
      }
      if (ts.isExpressionStatement(statement) && isRelease(statement.expression)) return true
      if (ts.isVariableStatement(statement)) {
        const list = statement.declarationList
        if (list.flags & ts.NodeFlags.Using && list.declarations.some((binding) => isFrame(binding.initializer))) {
          return true
        }
      }
      return onNext && ((onReturn && onThrow) || !hasExit(statement))
    }
    function transfersFrame(expression) {
      const value = origin(expression)
      return value?.capture === capture && ['capture()', 'capture().value'].includes(value.path)
    }

    if (!transfersFrame(body) && !releasesFrame(body, false, false, false)) {
      diagnose(capture, 'release CameraFrame with using frame = ... or frame.close()')
    }
  }

  function report(specifier) {
    if (!ts.isStringLiteralLike(specifier)) return
    if (/^\.\.?\//.test(specifier.text)) onRelativeImport(specifier.text)
    if (!hostInternal(specifier.text)) return
    diagnose(specifier, `use context for HTTP and voice; ${specifier.text} is type-only in MODs`)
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
    if (contextParameters.size && ts.isExpressionStatement(node)) {
      const target = callTarget(node.expression)
      if (resourceMethods.has(origin(target)?.path)) {
        diagnose(node, 'check the Result and manage the returned handle')
      }
    }
    if (contextParameters.size && ts.isCallExpression(node)) checkFrame(node)
    ts.forEachChild(node, visit)
  }
  function recordWrite(target, assignment) {
    const node = unwrap(target)
    if (ts.isIdentifier(node)) {
      const binding = declaration(node)
      if (!binding) return
      const assignments = writes.get(binding) ?? []
      assignments.push(assignment)
      writes.set(binding, assignments)
    } else if (ts.isArrayLiteralExpression(node)) {
      for (const element of node.elements) recordWrite(element, assignment)
    } else if (ts.isObjectLiteralExpression(node)) {
      for (const property of node.properties) {
        if (ts.isSpreadAssignment(property)) recordWrite(property.expression, assignment)
        else if (ts.isPropertyAssignment(property)) recordWrite(property.initializer, assignment)
        else if (ts.isShorthandPropertyAssignment(property)) recordWrite(property.name, assignment)
      }
    } else if (ts.isSpreadElement(node)) {
      recordWrite(node.expression, assignment)
    } else if (ts.isBinaryExpression(node) && node.operatorToken.kind === ts.SyntaxKind.EqualsToken) {
      recordWrite(node.left, assignment)
    }
  }

  function discoverWrites(node) {
    ts.forEachChild(node, discoverWrites)
    if (ts.isCallExpression(node) && ts.isIdentifier(unwrap(node.expression))) {
      const binding = declaration(unwrap(node.expression))
      const called = binding && ts.isVariableDeclaration(binding) ? unwrap(binding.initializer) : binding
      if (called && (ts.isFunctionDeclaration(called) || ts.isArrowFunction(called) || ts.isFunctionExpression(called))) {
        functionCalls.push({ called, node })
      }
    }
    if (ts.isBinaryExpression(node) && node.operatorToken.kind >= ts.SyntaxKind.FirstAssignment &&
      node.operatorToken.kind <= ts.SyntaxKind.LastAssignment) {
      recordWrite(node.left, node)
    } else if (
      node.parent &&
      (ts.isForOfStatement(node.parent) || ts.isForInStatement(node.parent)) &&
      node.parent.initializer === node &&
      !ts.isVariableDeclarationList(node)
    ) {
      recordWrite(node, node)
    }
  }
  discoverContexts(source)
  if (contextParameters.size) {
    discoverWrites(source)
    for (const [binding, assignments] of writes) {
      const writers = new Set(assignments.map(enclosingFunction))
      for (const { called, node } of functionCalls) {
        if (writers.has(called) && !contains(called, binding)) assignments.push(node)
      }
      assignments.sort((left, right) => left.end - right.end)
    }
  }
  visit(source)
  return diagnostics
}

const extensions = ['.ts', '.js', '.tsx', '.jsx', '.mts', '.mjs', '.cts', '.cjs']

function isSource(file) {
  return extensions.includes(path.extname(file)) && !/\.d\.[cm]?ts$/.test(file)
}

function platformSection(platforms, target) {
  const entries = Object.entries(platforms ?? {})
  const parts = target.split('/')
  while (parts.length) {
    const name = parts.join('/')
    const match = entries.find(([key]) => {
      if (key.endsWith('/*')) return name.startsWith(key.slice(0, -1))
      if (key.startsWith('*/')) return name.endsWith(key.slice(1))
      return key === name
    })
    if (match) return match[1]
    parts.pop()
  }
  return platforms?.['...']
}

function expandVariables(value, variables, resolving = new Set()) {
  if (typeof value !== 'string') return undefined
  const expanded = value.replace(/\$\(([^)]+)\)/g, (reference, key) => {
    if (resolving.has(key)) return reference
    return expandVariables(variables.get(key), variables, new Set([...resolving, key])) ?? reference
  })
  return expanded.includes('$(') ? undefined : expanded
}

function collectBuild(directory, build, variables) {
  for (const [key, value] of Object.entries(build ?? {})) {
    const name = key.endsWith(' ?=') ? key.slice(0, -3) : key
    if (name !== key && variables.has(name)) continue
    const resolved = expandVariables(value, variables) ?? value
    variables.set(
      name,
      typeof resolved === 'string' && resolved.startsWith('./') ? path.resolve(directory, resolved) : resolved,
    )
  }
}

export function checkProject(input, target, env = process.env) {
  input = path.resolve(input)
  const root = path.dirname(input)
  const scannedSources = new Set()
  const manifests = new Map()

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

  function readManifest(file) {
    if (!manifests.has(file)) manifests.set(file, JSON.parse(readFileSync(file, 'utf8')))
    return manifests.get(file)
  }

  function moduleSources(directory, entries, variables) {
    const sources = new Set()
    for (const entry of [entries].flat()) {
      const source = expandVariables(typeof entry === 'string' ? entry : entry?.source, variables)
      if (source === undefined) continue
      const candidate = path.resolve(directory, source)
      const name = path.basename(candidate)
      const star = name.lastIndexOf('*')
      if (star >= 0) {
        const folder = path.dirname(candidate)
        if (!existsSync(folder)) continue
        for (const file of readdirSync(folder)) {
          if (!file.startsWith('.') && file.startsWith(name.slice(0, star))) sources.add(path.join(folder, file))
        }
      } else {
        sources.add(candidate)
        for (const extension of extensions) sources.add(candidate + extension)
      }
    }
    return sources
  }

  function* includedManifests(directory, include, variables) {
    for (const entry of [include].flat()) {
      const expanded = expandVariables(entry, variables)
      if (expanded === undefined) continue
      const manifest = path.resolve(directory, expanded)
      const stat = statSync(manifest, { throwIfNoEntry: false })
      const included = stat?.isDirectory() ? path.join(manifest, 'manifest.json') : manifest
      if (stat && existsSync(included)) yield included
    }
  }

  function collectModules(directory, modules, sources, exclusions, variables) {
    for (const [name, entries] of Object.entries(modules ?? {})) {
      const destination = name === '~' ? exclusions : sources
      for (const source of moduleSources(directory, entries, variables)) destination.add(source)
    }
  }

  function checkSources(sources, exclusions) {
    for (const source of sources) {
      if (!exclusions.has(source)) checkSource(source)
    }
  }

  const variables = new Map(Object.entries(env))
  variables.set('NAME', path.basename(root))
  const visited = new Set()
  function collect(file, selectPlatform, buildVariables, sections, visited) {
    if (visited.has(file)) return
    visited.add(file)
    const directory = path.dirname(file)
    const manifest = readManifest(file)
    const platform = selectPlatform(manifest)
    const selected = platform ? [manifest, platform] : [manifest]
    for (const section of selected) collectBuild(directory, section.build, buildVariables)
    for (const section of selected) {
      sections.push({ directory, modules: section.modules })
      for (const included of includedManifests(directory, section.include, buildVariables)) {
        collect(included, selectPlatform, buildVariables, sections, visited)
      }
    }
  }

  if (target !== undefined) {
    const separator = target.indexOf('/')
    variables.set('PLATFORM', separator < 0 ? target : target.slice(0, separator))
    if (separator >= 0) variables.set('SUBPLATFORM', target.slice(separator + 1))
    const sections = []
    collect(input, (manifest) => platformSection(manifest.platforms, target), variables, sections, visited)
    const sources = new Set()
    const exclusions = new Set()
    for (const { directory, modules } of sections) {
      collectModules(directory, modules, sources, exclusions, variables)
    }
    checkSources(sources, exclusions)
    const name = expandVariables(variables.get('NAME'), variables)
    return { archiveName: name || path.basename(root) }
  }

  function checkManifest(file, inheritedExclusions, inheritedVariables) {
    if (visited.has(file)) return
    visited.add(file)
    const directory = path.dirname(file)
    const manifest = readManifest(file)
    function checkSection(section, exclusions, buildVariables) {
      collectBuild(directory, section.build, buildVariables)
      const includes = []
      const seen = new Set(visited)
      for (const included of includedManifests(directory, section.include, buildVariables)) {
        includes.push(included)
        collect(included, () => undefined, buildVariables, [], seen)
      }
      const sources = new Set()
      collectModules(directory, section.modules, sources, exclusions, buildVariables)
      for (const included of includes) checkManifest(included, exclusions, new Map(buildVariables))
      checkSources(sources, exclusions)
    }
    const exclusions = new Set(inheritedExclusions)
    const buildVariables = new Map(inheritedVariables)
    checkSection(manifest, exclusions, buildVariables)
    for (const platform of Object.values(manifest.platforms ?? {})) {
      checkSection(platform, new Set(exclusions), new Map(buildVariables))
    }
    visited.delete(file)
  }

  checkManifest(input, new Set(), variables)
}
