import definitions from 'miniapp'
import { equal } from 'testing/assert'

equal(definitions.length, 3, 'one archive should register all three mini apps')
equal(definitions[0].id, 'sample.stackchan-jump', 'the first game should be Stack-chan JUMP')
equal(definitions[1].id, 'sample.stackchan-catch', 'the second game should be Stack-chan CATCH')

equal(definitions[2].id, 'sample.ui-playground', 'the third mini app should be UI Playground')

trace('@@STACKCHAN_TEST:PASS@@\n')
