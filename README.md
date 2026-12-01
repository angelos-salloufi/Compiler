# Alpha Compiler and Virtual Machine

This project implements Alpha, a dynamically typed scripting language with functions as values and tables for both arrays and dictionaries. The final compiler translates Alpha source into bytecode for the Alpha Virtual Machine (AVM).

| Directory | What it contains |
| --- | --- |
| [`phase1/`](phase1/) | Lexical analysis with Flex |
| [`phase2/`](phase2/) | Bison parser, semantic checks, and scoped symbol table |
| [`phase3/`](phase3/) | Intermediate code generation using quads |
| [`phase4and5/`](phase4and5/) | Target code generation, bytecode, and the AVM |
| [`tests/`](tests/) | Alpha examples and error cases, grouped by phase |


## Build and run

Use a Linux shell with GNU Make, Flex, Bison, and a C++17-capable `g++`. On Windows, you can use a Linux distribution in WSL with these tools installed.

```sh
cd phase4and5
make
./al ../tests/tests_phase2/Working/GlobalAndLocal.asc
./avm ../tests/tests_phase2/Working/GlobalAndLocal.abc
```

The example prints `0` and `1` on separate lines. The compiler writes `quads.txt` in the current directory and places the `.tcode` listing and `.abc` bytecode beside the input file. Source examples use both `.asc` and `.alpha`.

## Alpha language reference

This reference describes the implementation in [`phase4and5`](phase4and5/), based on the [scanner](phase4and5/scanner.l), [parser](phase4and5/parser.y), [intermediate code generator](phase4and5/ir.cpp), and [virtual machine](phase4and5/avm.cpp).

### Lexical rules and values

- Identifiers are case-sensitive and match `[A-Za-z][A-Za-z0-9_]*`. Examples include `count`, `item_2`, and `totalValue`.
- Reserved words are `if`, `else`, `while`, `for`, `function`, `return`, `break`, `continue`, `and`, `not`, `or`, `local`, `true`, `false`, and `nil`.
- Use `//` for line comments and `/* ... */` for block comments. Block comments can nest. Whitespace outside strings separates tokens and is otherwise ignored.
- Numeric literals are whole numbers such as `12` or decimals such as `12.5`, with digits on both sides of the decimal point. A leading minus is a unary operator. Both literal forms produce the VM's `number` type.
- Strings use double quotes and can span lines. Supported escapes include `\n`, `\t`, `\\`, `\"`, `\'`, `\b`, `\r`, `\f`, `\a`, `\v`, and a backslash followed by a space. Unrecognized escapes produce a warning and are kept in the string.
- `true` and `false` are booleans. `nil` is an explicit value. An uninitialized variable has the runtime type `undefined`. Tables, user functions, and library functions are also values.

### Variables and scope

| Form | Lookup rule |
| --- | --- |
| `name` | Searches from the current scope outward. If the name is absent, the compiler creates a variable in the current scope. |
| `local name` | Uses or creates a variable in the current scope, so a variable from an outer block can be shadowed. |
| `::name` | Looks up an existing binding in global scope. A missing global is a semantic error. |

Braces introduce block scope. A function's parameters share the scope of its outermost body block. Functions can see globals and visible function names. A reference across a function boundary to an outer local or parameter is a semantic error.

Library names are reserved for the built-in functions. Creating a variable that shadows an active function is a semantic error, as are duplicate formal parameters and function definitions that reuse a name in the same scope. Function names themselves cannot be assigned to or incremented, but a variable can hold a function value.

### Expressions and operators

The parser declares the following precedence from lowest to highest. Parentheses can also group an expression explicitly.

| Operators or syntax | Associativity |
| --- | --- |
| `=` | Right |
| `or` | Left |
| `and` | Left |
| `==`, `!=` | Non-associative |
| `<`, `<=`, `>`, `>=` | Non-associative |
| `+`, `-` (binary) | Left |
| `*`, `/`, `%` | Left |
| `not`, unary `-`, `++`, `--` | Right |
| `.`, `..` | Left |
| `[]` | Left |
| `()` | Left |

- Assignment returns the assigned value, so `a = b = 3;` sets both variables. An assignment target can be a variable or a table member.
- Prefix `++` and `--` give the updated value. Postfix forms give the original value. The target must be an assignable location containing a number.
- Arithmetic and ordering comparisons require numbers. Division and remainder by zero are runtime errors. `%` computes a floating-point remainder.
- `and` and `or` short-circuit and produce booleans. Conditions and logical operators treat `false`, `nil`, `0`, and `""` as false. Nonzero numbers, nonempty strings, tables, and functions are true. Testing an undefined value causes a runtime error.
- `==` and `!=` compare numbers and strings by value, tables by identity, and functions by identity. If either operand is `nil`, equality is true only when both are `nil`. Otherwise, a boolean operand makes the VM compare both operands by truth value. Other mixed-type equality comparisons and comparisons involving undefined values cause runtime errors.

### Statements and control flow

| Form | Rule |
| --- | --- |
| `expr;` or `;` | Evaluate an expression or execute an empty statement. |
| `{ statements }` | Group zero or more statements into a block. |
| `if (condition) statement` | Execute the statement when the condition is true. An optional `else statement` binds to the nearest unmatched `if`. |
| `while (condition) statement` | Test the condition before each iteration. |
| `for (init; condition; update) statement` | Run `init` once, then test the condition before each iteration and run `update` after the body. `init` and `update` are optional comma-separated expression lists. The condition is required, so use `true` for an indefinite loop. |
| `break;` and `continue;` | Use only inside a loop in the current function or at top level inside a loop. `break` exits the innermost loop. `continue` goes to the `while` test or the `for` update. |
| `return;` or `return expr;` | Use only inside a function. The parser accepts both forms. |

### Functions and calls

Define a named function with `function name(parameters) { ... }`. Parameter and argument lists can be empty, or contain comma-separated items. A standalone function definition needs no terminating semicolon. In an expression, wrap the function definition in parentheses.

```text
function twice(n) {
    return n * 2;
}

transform = (function(n) { return n + 1; });
answer = twice(transform(20));             // 42
immediate = (function() { return 7; })();  // 7
```

- Functions can be assigned to variables, stored in tables, passed as arguments, and returned. If a call returns a function, `f()(x)` calls the returned function.
- Calls require a user or library function value. User functions accept extra arguments, which can be inspected with `totalarguments()` and `argument(i)`. Accessing a formal parameter for which no argument was supplied raises a runtime error.
- Use `return nil;` to return `nil`. In this implementation, a bare `return;` compiles without a value operand and raises a VM error when reached. Falling off the end leaves the VM's return value as it was.

### Tables and method calls

```text
empty = [];
items = [10, 20, 30];
record = [{"name": "Alpha"}, {"count": items[0]}];
record.count++;
record.name = nil;
```

- List literals assign numeric keys starting at `0`. Keyed literals use one `{key: value}` pair per entry. Use one literal form at a time.
- The VM accepts number and string keys, including both in the same table. `record.count` and `record["count"]` use the same string key. Member access can be chained and can follow a call that returns a table.
- Reading a missing key returns `nil`. Assigning `nil` to a member removes that key. Assigning a table to another variable shares the same table. Use `objectcopy` for a shallow copy.
- `record..method(x)` looks up the `"method"` member and passes `record` first, followed by `x`. The ordinary call `record.method(x)` passes only `x`.

```text
counter = [{"value": 0}, {"add": (function(self, amount) {
    self.value = self.value + amount;
    return self.value;
})}];

print(counter..add(5), "\n");  // Prints 5 followed by a newline.
```

### Built-in functions

| Function | Behavior |
| --- | --- |
| `print(...)` | Writes its arguments in order without separators or an automatic newline. Returns `nil`. |
| `input()` | Reads and trims one line. Quoted input yields a string. Otherwise, the VM recognizes booleans, `nil`, and numbers, or returns the text as a string. End of input returns `nil`. |
| `objectmemberkeys(table)` | Returns the table's keys in a zero-indexed table, with numbers in ascending order followed by strings in lexicographic order. |
| `objecttotalmembers(table)` | Returns the count of stored members. |
| `objectcopy(table)` | Returns a shallow copy. Nested table values are shared. |
| `totalarguments()` | Returns the number of actual arguments to the enclosing user function, or `nil` at top level. |
| `argument(index)` | Returns an actual argument to the enclosing user function by zero-based index, or `nil` for an out-of-range index or a top-level call. |
| `typeof(value)` | Returns `"number"`, `"string"`, `"boolean"`, `"table"`, `"userfunction"`, `"libraryfunction"`, `"nil"`, or `"undefined"`. |
| `strtonum(string)` | Parses a numeric string. Returns `nil` if the conversion fails. |
| `sqrt(number)` | Returns a square root, or `nil` for a negative input. |
| `cos(degrees)`, `sin(degrees)` | Compute cosine and sine with the angle in degrees. |
