# Chirp/Chirm Grammar

This document gives a concise overview of the Chirm text format using standard EBNF notation.

## Core grammar

```ebnf
document        = document-item* ;

document-item   = include
                | section
                | user-data
                | comment ;

include         = "@include" , "(" , string , ")" ;

section         = "%" , identifier , "%" , section-item* ;

section-item   = count
                | row
                | property
                | comment ;

count           = "count" , integer-expression ;

row             = "%{" , value-list? , "}%" ;

property        = identifier , "=" , value ;

user-data       = "@" , identifier , "{" , user-data-item* , "}" ;

user-data-item  = user-data
                | property
                | comment ;

value-list      = value , { "," , value } ;

value           = string
                | integer-expression
                | float
                | boolean
                | null
                | identifier
                | tuple ;

integer-expression = xor , { "|" , xor } ;
xor             = and , { "^" , and } ;
and             = shift , { "&" , shift } ;
shift           = unary , { ("<<" | ">>") , unary } ;
unary           = "~" , unary | integer | integer-name | "(" , integer-expression , ")" ;
integer-name    = identifier ;  (* supplied by the consuming application *)
tuple           = "(" , [ value-list , [ "," ] ] , ")" ;

boolean         = "true"
                | "false" ;

null            = "null" ;

identifier      = identifier-start , identifier-part* ;

identifier-start
                = letter
                | "_" ;

identifier-part = letter
                | digit
                | "_"
                | "."
                | "-"
                | "$"
                | "/" ;

string          = '"' , string-character* , '"' ;

integer         = sign? , (digit , digit* | ("0x" | "0X") , hex-digit+
                          | ("0b" | "0B") , ("0" | "1")+) ;
hex-digit       = digit | "a".."f" | "A".."F" ;

float           = sign? , (
                    digit , digit* , "." , digit* , exponent? , float-suffix?
                  | "." , digit , digit* , exponent? , float-suffix?
                  ) ;

exponent        = ("e" | "E") , sign? , digit , digit* ;

float-suffix    = "f" | "F" ;

sign            = "+" | "-" ;

comment         = "#" , character-except-newline* ;

letter          = "A".."Z"
                | "a".."z" ;

digit           = "0".."9" ;
```

## Integer expressions

Integer values accept bitwise operators. From tightest to loosest, precedence is
`~`, then `<<` and `>>`, then `&`, then `^`, then `|`. Binary operators
associate left to right. For example, `1 << 0 | 1 << 2` gives 5. Shifts accept
counts from 0 through 63. Left shift discards bits outside the 64-bit word,
and right shift sign-extends. Hexadecimal and binary literals can specify any
64-bit pattern. An application can supply integer names through the parser's
resolver. Quoted names remain strings.

Parentheses can group operands, as in `(0x01 | 0x04) & ~0x02`. In a value
position, `(1)` retains its original meaning as a one-element tuple.
`(1 | 4)` groups an expression, and `(1 | 4,)` explicitly makes a tuple
containing that expression. A comment or newline may follow an operator.

## Include paths

The parser treats the include target as a string. The loader applies the include-path policy:

```ebnf
include-path    = absolute-path
                | project-path ;

absolute-path   = "/" , path-component , { "/" , path-component } ;

project-path    = "$/" , path-component , { "/" , path-component } ;

path-component  = identifier-part , identifier-part* ;
```

Examples:

```text
@include("/absolute/path/file.chirm")
@include("$/materials/example_materials.chirm")
```

Ordinary relative paths are not valid under the loader's include-path policy:

```text
@include("materials/file.chirm")
```

## Example

```text
chirp_model

@include("$/materials/example_materials.chirm")

@game
{
    collision_layer = 4
    dynamic = true
    mass = 12.5

    @physics
    {
        enabled = true
    }
}

%vertices%
count 1

%{
    (0.f, 0.f, 0.f, 0.f),
    (0.f, 0.f, 0.f, 0.f),
    (0.f, 0.f),
    (255, 255, 255, 255)
}%

%surfaces%
count 1

%{ 0, SimpleBlend }%
```

## Structural model

```text
document
├── include*
├── section*
│   ├── count?
│   ├── property*
│   └── row*
├── user-data*
│   ├── property*
│   └── user-data*
└── comment*
```

User-data is recursive, so namespaces may be nested to arbitrary depth.

The grammar describes syntax only. Section semantics and the meaning of user-data namespaces are defined by schemas and higher-level adapters.
