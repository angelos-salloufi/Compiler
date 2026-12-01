/*
 * 	@version 7/12/2025
 * 	file: tokens macros
 * 	description:
 * 	This is a temporary file (only for phase 1)
 * 	it was created so we don't need to change the
 * 	values in the scanner.l , since we return TOKENS
 * 	we already have implemented the parser.h for phase2
 * 	but we don't use it here.
 *
 * */

#define INT 		73
#define FLOAT	 	74
#define IF	 	11
#define ELSE	 	12
#define WHILE	 	13
#define FOR	 	14
#define FUNCTION	15
#define RETURN		16
#define BREAK		17
#define CONTINUE	18
#define AND	 	19
#define NOT	 	20
#define OR	 	21
#define LOCAL	 	22
#define TRUE	 	23
#define FALSE	 	24
#define NIL	 	25
#define EQUAL	 	36
#define NOT_EQUAL	37
#define DOUBLE_PLUS	38
#define DOUBLE_MINUS	39
#define GREATER	 	40
#define LESS	 	41
#define GREATER_EQUAL	42
#define LESS_EQUAL	43
#define DOUBLE_COLON	59
#define DOTS	 	61
#define ID		10
#define LINE_COMMENT	71
#define BLOCK_COMMENT 	72
