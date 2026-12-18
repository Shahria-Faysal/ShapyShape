# MotionC Language Reference and Grammar

This document describes the MotionC language exactly as the compiler accepts it.
It has three parts, one for each compiler stage that checks the program:

1. **Lexical grammar**: the words (tokens) of the language. Checked by the lexer.
2. **Syntax grammar**: how tokens may be combined (EBNF). Checked by the parser.
3. **Semantic rules**: what a correct program must also satisfy. Checked by
   semantic analysis.

A complete example comes first.

```
// A red box slides right while a blue ball pulses.
canvas 800 600 {
    background: "#101820";
    fps: 60;
    duration: 4s;
}

rectangle box {
    position(100, 300);
    size(120, 80);
    fill("#FF5733");
    animate {
        x: 100 -> 700;
        duration: 3s;
        ease: easeInOut;
    }
}

circle ball {
    position(400, 150);
    radius(40);
    fill("#00C2FF");
    animate {
        loop: true;
        keyframe 0s { scale(1);   opacity(100); }
        keyframe 1s { scale(1.5); opacity(40); }
        keyframe 2s { scale(1);   opacity(100); }
    }
}
```

## Coordinate system

- The origin `(0, 0)` is the **top-left** corner of the canvas. `x` grows to
  the right and `y` grows **downwards**.
- `position(x, y)` is the **center** of a shape.
- Rotation is in degrees. Positive values turn **clockwise** on screen.
- Rotation and scale happen around the shape's center. A line turns around its
  midpoint.
- Shapes are drawn in the order they are written, so later shapes cover
  earlier ones.

---

## 1. Lexical grammar (stage 2: lexer)

The source is plain text (ASCII or UTF-8). A UTF-8 byte order mark at the
start and Windows `\r\n` line endings are both accepted.

| Token | Rule | Examples |
|---|---|---|
| whitespace | space, tab, `\r`, `\n` (ignored) | |
| comment | `//` up to the end of the line (ignored) | `// note` |
| IDENTIFIER | letter or `_`, then letters, digits or `_` | `box`, `ball_2`, `x` |
| keyword | an identifier spelled like a keyword (list below) | `circle`, `fill` |
| INTEGER | one or more digits | `800`, `0` |
| FLOAT | digits `.` digits | `1.5`, `0.25` |
| TIME | INTEGER or FLOAT directly followed by `s` | `4s`, `0.5s` |
| STRING | `"` any characters except `"` and newline `"` | `"#FF5733"` |
| ARROW | `->` | |
| MINUS | `-` (for negative numbers) | `-50` |
| punctuation | `{` `}` `(` `)` `,` `:` `;` | |

Keywords (case-sensitive):

```
canvas  background  fps  duration
rectangle  circle  ellipse  line  polygon
position  size  radius  radiusX  radiusY  corners  start  end
fill  stroke  strokeWidth  rotate  scale  opacity
animate  keyframe  loop  ease  linear  easeIn  easeOut  easeInOut
true  false
```

Lexical errors (`Lexical Error:`):

- a character that is not part of the language, e.g. `@`, `#` outside a string
- a string that is not closed before the end of the line
- a number with a suffix other than `s`, e.g. `5ms`, `10px`
- a block comment `/* ... */`, since only `//` comments exist

---

## 2. Syntax grammar (stage 3: parser)

Notation (EBNF): `[ x ]` means optional, `{ x }` means zero or more times,
`|` separates alternatives, and quoted text is a literal token. The parser is
a handwritten **recursive-descent** parser: each rule below is one C function
in `src/compiler/parser.c`.

```ebnf
program        = canvas , { shape } , EOF ;

(* ---- canvas ---- *)
canvas         = "canvas" , INTEGER , INTEGER , "{" , { canvas_setting } , "}" ;
canvas_setting = "background" , [ ":" ] , STRING , ";"
               | "fps"        , [ ":" ] , number , ";"
               | "duration"   , [ ":" ] , TIME   , ";" ;

(* ---- shapes ---- *)
shape          = shape_kind , IDENTIFIER , "{" , { property | animation } , "}" ;
shape_kind     = "rectangle" | "circle" | "ellipse" | "line" | "polygon" ;

property       = property_name , "(" , argument , { "," , argument } , ")" , ";" ;
property_name  = "position" | "size" | "radius" | "radiusX" | "radiusY"
               | "corners" | "start" | "end" | "fill" | "stroke"
               | "strokeWidth" | "rotate" | "scale" | "opacity" ;
argument       = number | STRING ;
number         = [ "-" ] , ( INTEGER | FLOAT ) ;

(* ---- animation ---- *)
animation      = "animate" , "{" , { anim_item } , "}" ;
anim_item      = "duration" , ":" , TIME , ";"
               | "ease"     , ":" , easing , ";"
               | "loop"     , ":" , ( "true" | "false" ) , ";"
               | tween
               | keyframe ;
easing         = "linear" | "easeIn" | "easeOut" | "easeInOut" ;
tween          = tween_target , ":" , number , "->" , number , ";" ;
tween_target   = IDENTIFIER | property_name ;          (* x, y, rotate, scale, opacity *)
keyframe       = "keyframe" , TIME , "{" , { property } , "}" ;
```

Notes:

- The `:` in canvas settings is optional, so `fps 30;` and `fps: 30;` are
  both accepted. Inside `animate` the `:` is required.
- Each canvas setting, and each of `duration`, `ease` and `loop` in one
  `animate` block, may appear at most once (a repeat is a syntax error).
- A shape may have more than one `animate` block (for example one with
  tweens and one with keyframes).
- The parser stops at the **first** syntax error (`Syntax Error:`), because
  after an error the rest of the token stream usually cannot be trusted.
- When an identifier appears where a keyword was expected, the message
  suggests the closest keyword: `found identifier 'postion'. Did you mean
  'position'?`

---

## 3. Semantic rules (stage 5: semantic analysis)

A program that parses can still be wrong. Semantic analysis checks the rules
below, reports **every** problem it finds (sorted by line), and fills the
**symbol table** with the shape names. Its messages start with
`Semantic Error:`.

### Canvas

| Setting | Rule | Default |
|---|---|---|
| width, height | whole number, 1 to 8192 pixels | (required) |
| `background` | color `"#RRGGBB"` | black |
| `fps` | greater than 0, at most 120 | 30 |
| `duration` | greater than 0s, at most 3600s | (required) |

### Shapes and properties

Shape names must be unique. `position` and the shape-specific size are required.

| Property | Arguments | Valid values | Allowed on | In keyframes |
|---|---|---|---|---|
| `position(x, y)` | 2 numbers | any | all except line | yes |
| `size(w, h)` | 2 numbers | > 0 | rectangle | no |
| `radius(r)` | 1 number | > 0 | circle, polygon | no |
| `radiusX(r)`, `radiusY(r)` | 1 number | > 0 | ellipse | no |
| `corners(n)` | 1 number | whole number 3 to 64 | polygon | no |
| `start(x, y)`, `end(x, y)` | 2 numbers | any | line | no |
| `fill("#RRGGBB")` | 1 string | color | all except line | no |
| `stroke("#RRGGBB")` | 1 string | color | all | no |
| `strokeWidth(w)` | 1 number | > 0 | all | no |
| `rotate(deg)` | 1 number | any (degrees) | all | yes |
| `scale(f)` | 1 number | > 0 | all | yes |
| `opacity(p)` | 1 number | 0 to 100 (percent) | all | yes |

Required properties: rectangle `position, size`; circle `position, radius`;
ellipse `position, radiusX, radiusY`; line `start, end`; polygon
`position, radius, corners`. A property may appear only once per shape.

Default style: no fill, no stroke, stroke width 1, rotate 0, scale 1, opacity 100.

### Animation

- Animatable properties: `x`, `y`, `rotate`, `scale`, `opacity`. A line has
  no position, so `x` and `y` cannot be animated on a line.
- **Tween** (`x: 100 -> 700;`): the block must have a `duration`. All tweens
  in a block start at 0s and last `duration`.
- **Keyframes** (`keyframe 2s { ... }`): times must increase strictly and
  must not exceed the canvas duration. A `duration` setting is an error
  in a keyframe block, because the keyframe times already set the timing.
  Each keyframe must set at least one of `position`, `rotate`, `scale`,
  `opacity`.
- A property may be animated by only one tween or keyframe track per shape.
- `ease` (default `linear`) applies to every tween, and to every segment
  between two keyframes.
- `loop: true` repeats the block. For a tween the period is its `duration`.
  For keyframes the period is the time of the last keyframe, so all tracks of
  one block stay in step.

### Timing behaviour (runtime)

- Before an animation starts a property has its static value, and after it
  ends it **keeps its final value**.
- A keyframe track that does not start at 0s begins at the shape's static value.
- Easing functions, with `u` running from 0 to 1 in each segment:
  `linear = u`, `easeIn = u²`, `easeOut = 1 - (1 - u)²`,
  `easeInOut = 2u²` for `u < 0.5`, else `1 - 2(1 - u)²`.

### Error message format

Every compiler error has the same two-line shape, so editors and tests can
read it:

```
file.motion:LINE:COLUMN
Lexical Error | Syntax Error | Semantic Error: message
```
