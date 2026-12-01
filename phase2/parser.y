%{

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "symtable.h"


int yyerror (char* yaccProvideMessage);

/*list to store grammar rules*/
struct grammar_rules{

	char* rule_type;
	char* exact_rule;
	struct grammar_rules* next;
};
struct grammar_rules* grammar_head;
struct grammar_rules* current_grammar_node;
/*function to place a grammar rule into the grammar list*/
void add_kanonas(const char* rule_type,const char* exact_rule);
void print_grammar_list(void);
int yylex (void);

extern int yylineno;
//extern char * yyval;
extern char * yytext;
extern FILE * yyin;
extern FILE * yyout;
int scope=0, i=0, FunctionFlag = 0, ArrayFlag = 0;
char dflt_name[3] = "$_ "; //default func name 

SymTable_T *oSymTable;

/*---------- For phase 2 ---------- */

#define FUNC_STACK_MAX 128
static int func_base_stack[FUNC_STACK_MAX];
static int func_top = -1;

/* each function sees a different scope*/
static int in_function(void){ return func_top >= 0; }
static int cur_func_base_scope(void){ return func_base_stack[func_top]; }

/* for inserting*/
static Binding* current_function_node = NULL; 

/* for debugging (not correctness)*/
static void semerror(const char* msg, const char* name){
    if (name)
        fprintf(stderr, "SEMANTIC ERROR: %s '%s' at line %d\n", msg, name, yylineno);
    else
        fprintf(stderr, "SEMANTIC ERROR: %s at line %d\n", msg, yylineno);
}

/* Scope management*/

/* Enter function scope at '(' before idlist, marks next { so we don't +1 the scope. */
static void enter_function_scope(void){
    scope++;
    if (func_top + 1 >= FUNC_STACK_MAX) {
        semerror("function nesting too deep", NULL);
        return;
    }
    func_base_stack[++func_top] = scope;
    FunctionFlag = 1; /* tells block '{' to not increment the scope */
}

/* remove scope after function ends*/
static void leave_function_scope(void){
    if (func_top >= 0) func_top--;
    current_function_node = NULL;
}

/* enter a normal block scope: '{' */
static void enter_block_scope(void){
    if (FunctionFlag) {
	//if function flag just consume the flag and return
        FunctionFlag = 0;
        return;
    }
    scope++;
}

/* exit any scope: '}' */
static void exit_any_scope(void){
    SymTable_hide_scope(oSymTable, scope);
    scope--;
}

/* visibility helper, inside nested functions, outer locals/formals are not accessible */
static int is_accessible_from_here(const Binding* b){
    if (!b) return 0;

    /* functions are always visible if active */
    if (b->type == USERFUNC || b->type == LIBFUNC) return 1;

    /* globals (scope 0) are visible everywhere */
    if (b->scope == 0) return 1;

    /* not inside a function: normal block scoping */
    if (!in_function()) return 1;

    /* inside a function: you can only access vars/formals with scope >= current function base scope */
    if ((b->type == LOCAL_VAR || b->type == FORMAL) && b->scope >= cur_func_base_scope())
        return 1;

    return 0;
}

/* lookup for simple id: search outwards scopes , but enforce function-boundary rule for vars/formals */
static Binding* lookup_visible_id(const char* name){
    for (int s = scope; s >= 0; --s) {
        Binding* b = SymTable_lookup_in_scope(oSymTable, name, s, 1);
        if (!b) continue;

        if (is_accessible_from_here(b)) return b;

        /* found but not accessible,this is an error */
        semerror("identifier not accessible from nested function", name);
        return NULL;
    }
    return NULL;
}

/* variable declaration/creation checks */
static int name_collides_with_active_function(const char* name){
    /* if any active function exists with this name in visible scopes -> cannot define variable */
    for (int s = scope; s >= 0; --s) {
        Binding* b = SymTable_lookup_in_scope(oSymTable, name, s, 1);
        if (!b) continue;
        if ((b->type == USERFUNC || b->type == LIBFUNC) && is_accessible_from_here(b))
            return 1;
    }
    return 0;
}

static Binding* create_variable_here(const char* name){
    if (SymTable_is_libfunc_name(oSymTable, name)) {
        semerror("cannot shadow library function", name);
        return NULL;
    }
    /* can do local f and even if there is function f in outer scope
    if (name_collides_with_active_function(name)) {
        semerror("variable name collides with active function", name);
        return NULL;
    }
    */
    TYPE t = (scope == 0) ? GLOBAL_VAR : LOCAL_VAR;
    return SymTable_insert(oSymTable, name, t, (unsigned int)yylineno, scope, 1);
}
%}

%code requires {
typedef struct alpha_token_t{
    unsigned int  numline;
    unsigned int  numToken;
    char*         content;
    char*         type;
    char*         specific_type;
    char*         extra;
} alpha_token_t;
}

%union {
    alpha_token_t* tok;
    Binding* sym;
    char*  stringValue;
    int    intValue;
    double realValue;
}

/* TOKENS */
%start program

%token '+'
%token ';'
%token GREATER
%token GREATER_EQUAL
%token LESS
%token LESS_EQUAL
%token EQUAL
%token NOT_EQUAL
%token AND
%token OR
%token UMINUS
%token NOT
%token DOUBLE_PLUS
%token DOUBLE_MINUS
%token <tok> ID
%token LOCAL 
%token DOUBLE_COLON
%token FUNCTION
%token <tok> NUMBER
%token <tok> STRING
%token NIL
%token TRUE
%token FALSE
%token IF
%token ELSE 
%token WHILE 
%token FOR
%token RETURN 
%token BREAK
%token CONTINUE
%token DOTS

//need lvalue to do check function as lvalue
%type <sym> lvalue

/*Precedence of operators lower -> higher*/
%right '='
%left OR
%left AND
%nonassoc EQUAL NOT_EQUAL
%nonassoc LESS LESS_EQUAL GREATER GREATER_EQUAL
%left '+' '-'
%left '*' '/' '%'
%right NOT DOUBLE_PLUS DOUBLE_MINUS UMINUS
%left '.' DOTS
%left '[' ']'
%left '(' ')'


%%

program: statements
{add_kanonas("program","statements");}
	   ;

statements
		: 	/*empty so statements can end at some point*/{}
		|	statements stmt {}
		  ;

stmt: expr ';'	{add_kanonas("stmt","expr ;");}
		|	ifstmt		{add_kanonas("stmt","ifstmt");}
		|	whilestmt	{add_kanonas("stmt","whilestmt");}
		|	forstmt		{add_kanonas("stmt","forstmt");}
		|	returnstmt	{add_kanonas("stmt","returnstmt");}
		|	BREAK ';'	{add_kanonas("stmt","returnstmt");}
		|	CONTINUE ';'	{add_kanonas("stmt","BREAK");}
		|	block		{add_kanonas("stmt","CONTINUE");}
		|	funcdef		{add_kanonas("stmt","funcdef");}
		|	';'	{add_kanonas("stmt",";");}
		;


expr: assignexpr	{add_kanonas("expr","assignexpr");}
		|expr '+' expr	{add_kanonas("expr","expr + expr");}
		|expr '-' expr  {add_kanonas("expr","expr - expr");}
		|expr '*' expr 	{add_kanonas("expr","expr * expr");}
		|expr '/' expr 	{add_kanonas("expr","expr / expr");}
		|expr '%' expr 	{add_kanonas("expr","expr \% expr");}
		|expr GREATER expr 	{add_kanonas("expr","expr GREATER expr");}
		|expr GREATER_EQUAL expr	{add_kanonas("expr","GREATER_EQUAL expr");}
		|expr LESS expr 	{add_kanonas("expr","expr LESS expr");}
		|expr  LESS_EQUAL expr {add_kanonas("expr","LESS_EQUAL expr");}
		|expr EQUAL expr {add_kanonas("expr","EQUAL");}
		|expr NOT_EQUAL expr {add_kanonas("expr","NOT_EQUAL_");}
		|expr AND expr 	{add_kanonas("expr","expr AND expr");}
		|expr OR expr	{add_kanonas("expr","expr OR expr");}
		|term			{add_kanonas("expr","term");}
		;

term:	'(' expr ')'	{add_kanonas("term","( expr )");}
		|'-' expr %prec UMINUS	{add_kanonas("term","- expr");}
		|NOT expr 	{add_kanonas("term","NOT expr");}
		|DOUBLE_PLUS lvalue	{
						add_kanonas("term","DOUBLE_PLUS lvalue");
						if ($2 && ($2->type == USERFUNC || $2->type == LIBFUNC))
            						semerror("function used with ++", $2->name);
	    				}
		|lvalue DOUBLE_PLUS	{
						add_kanonas("term","lvalue DOUBLE_PLUS");
						if ($1 && ($1->type == USERFUNC || $1->type == LIBFUNC))
            						semerror("function used with ++", $1->name);
					}
		|DOUBLE_MINUS lvalue	{
						add_kanonas("term","DOUBLE_MINUS lvalue");
						if ($2 && ($2->type == USERFUNC || $2->type == LIBFUNC))
							semerror("function used with --", $2->name);}
		|lvalue DOUBLE_MINUS	{
						add_kanonas("term","lvalue DOUBLE_MINUS");
						if ($1 && ($1->type == USERFUNC || $1->type == LIBFUNC))
							semerror("function used with --", $1->name);
					}
		|primary 	{add_kanonas("term","primary");}
		;

assignexpr: lvalue'='expr{
			add_kanonas("assignexpr","lvalue = expr");
			if ($1 && ($1->type == USERFUNC || $1->type == LIBFUNC)) {
				semerror("function used as l-value", $1->name);
			}
		}
		; 

primary: lvalue	{add_kanonas("primary","lvalue");}
	   	|call	{add_kanonas("primary","call");}
		|objectdef	{add_kanonas("primary","objectdef");}
		|'('funcdef')'	{add_kanonas("primary","( funcdef )");}
		|const	{add_kanonas("primary","const");}
		;

lvalue:		ID{
			add_kanonas("lvalue","ID");
			const char* name = $1->content;
			Binding* b = lookup_visible_id(name);
			if (!b) {
				/* not found -> auto-declare variable in this scope */
				b = create_variable_here(name);
			}
			$$ = b; /* may be NULL idk*/
		}
	  	|LOCAL ID{
			add_kanonas("lvalue","LOCAL ID");
			const char* name = $2->content;
			/* local: only current scope lookup */
			Binding* b = SymTable_lookup_in_scope(oSymTable, name, scope, 1);
			if (!b) {
			    b = create_variable_here(name);
			} else {
			    /* local id refers to existing symbol in same scope */
			}
			$$ = b;
		}
		|DOUBLE_COLON ID{
			add_kanonas("lvalue","DOUBLE_COLON ID");
			const char* name = $2->content;
			Binding* b = SymTable_lookup_global(oSymTable, name, 1);
			if (!b) {
			    semerror("global identifier not found", name);
			}
			$$ = b;
		}
		|member{
			/* we can't represent access this lvalue as a binding, so $$=NULL*/
			add_kanonas("lvalue","member");
			$$ = NULL; 
		}
		;

member: lvalue '.' ID	{add_kanonas("member","lvalue . ID");}
	  	|lvalue '[' expr ']'	{add_kanonas("member","lvalue[ expr ]");}
		|call '.' ID	{add_kanonas("member","call . ID");}
		|call '[' expr ']'	{add_kanonas("member","call [ expr ]");}
		;

call: call '(' elist ')'	{add_kanonas("call","call ( elist )");}
		|lvalue callsuffix	{add_kanonas("call","lvalue callsufix");}
		|'(' funcdef ')' '(' elist ')'	{add_kanonas("call","( funcdef ) ( elist)");}
		;

callsuffix: normcall	{add_kanonas("callsufix","normcall");}
		|methodcall 	{add_kanonas("callsufix","methodcall");}
		;

normcall:'(' elist ')'	{add_kanonas("normcall","( elsit )");}
		;

methodcall: DOTS ID '(' elist ')'	{add_kanonas("methodcall","DOTS ID ( elist )");}
		  ;

elist:	expr expressions	{add_kanonas("elist","expr expressions");}
	 	|
		;

expressions: expressions ',' expr	{add_kanonas("esxpressions"," expressions , expr");}
		|
		;

objectdef:	'['	elist ']'	{add_kanonas("objectdef","[ elist ]");}
		| '[' indexed ']' {add_kanonas("objectdef","[ indexed ] ");}
		;

indexed: indexedelem indexs	{add_kanonas("indexed"," indexedelem indexs");}
   		;

indexs:	indexs ',' indexedelem	{add_kanonas("indexs","indexs , indexedelems");}
	  	|	{add_kanonas("indexs","");}
		;

indexedelem: '{' expr ':' expr '}'	{add_kanonas("indexedelem","{ expr : expr }");}
		;

block: 		'{' { enter_block_scope();}
     		statements 
		'}' {add_kanonas("block","[ statements* ]");
		     exit_any_scope();}
	 	;

funcdef: 	FUNCTION 
       		'('{/*anonymous function: create unique name and enter function scope*/
			char buff[64];
			snprintf(buff, sizeof(buff), "$f%d",++i);
			if(SymTable_is_libfunc_name(oSymTable, buff)) semerror("internal name collides (should not happen)",buff);
			current_function_node = SymTable_insert(oSymTable,buff,USERFUNC, (unsigned int)yylineno,scope,1);
			enter_function_scope();
		}
		idlist 
		')' 
		block	{
		add_kanonas("funcdef"," FUNCTION ( idlist ) block");
		leave_function_scope();
		}
		| FUNCTION ID 
		'(' {/* named function: insert in current scope, then enter function scope */
          		const char* fname = $2->content;
			if (SymTable_is_libfunc_name(oSymTable, fname)) {
			      semerror("cannot define function with library name", fname);
			} else {
				/* same-scope collision check */
				Binding* same = SymTable_lookup_in_scope(oSymTable, fname, scope, 1);
				if (same){ 
					semerror("redefinition in same scope",fname);	
					current_function_node = NULL;
				}else{
					current_function_node = SymTable_insert(oSymTable, fname, USERFUNC, (unsigned int)yylineno, scope, 1);
				}
			}
			enter_function_scope();
		}
		idlist ')' 
		block  {
		add_kanonas("funcdef","FUNCTION ID ( idlist ) block");
		leave_function_scope();
		}  
		;

const: NUMBER {add_kanonas("const","NUMBER");}
		|STRING	{add_kanonas("const","STRING");}
		|NIL	{add_kanonas("const","NIL");}
		|TRUE	{add_kanonas("const","TRUE");}
		|FALSE	{add_kanonas("const","FALSE");}
		;

idlist: 	ID{
			add_kanonas("idlist","ID idies");
			const char* arg = $1->content;
			if (SymTable_is_libfunc_name(oSymTable, arg)) {
				semerror("formal parameter shadows library function", arg);
			} else {
				Binding* dup = SymTable_lookup_in_scope(oSymTable, arg, scope, 1);
				if (dup) semerror("duplicate formal in same scope", arg);
				else {
					SymTable_insert(oSymTable, arg, FORMAL, (unsigned int)yylineno, scope, 1);
					if (current_function_node) SymTable_insert_arg(current_function_node, arg);
			      }
			  }
	      	} 
		idies
	 	| {add_kanonas("idlist","");}
		;

idies:		idies ',' ID	{
     				add_kanonas("idies","idies , ID");
				const char* arg = $3->content;
					if (SymTable_is_libfunc_name(oSymTable, arg)) {
						semerror("formal parameter shadows library function", arg);
					} else {
						Binding* dup = SymTable_lookup_in_scope(oSymTable, arg, scope, 1);
						if (dup) semerror("duplicate formal in same scope", arg);
						else {
							SymTable_insert(oSymTable, arg, FORMAL, (unsigned int)yylineno, scope, 1);
							if (current_function_node) SymTable_insert_arg(current_function_node, arg);
						}
					}
				}
	 	|{add_kanonas("idies","");}
		;

ifstmt: IF '(' expr ')' stmt	{add_kanonas("ifstmt","IF ( expr ) stmt");}
	  	|IF '(' expr ')' stmt ELSE stmt 	{add_kanonas("ifstmt","IF ( expr ) stmt ELSE stmt");}
	  	;


whilestmt: WHILE '(' expr ')' stmt	{add_kanonas("forstmt","WHILE ( expr ) stmt");}
	  	;

forstmt: FOR '(' elist ';' expr ';' elist ')' stmt {
       						add_kanonas("forstmt"," FOR ( elist ; expr ; elist ) stmt");
						}
	   ;

returnstmt: RETURN ';'	{add_kanonas("returnstmt","RETURN ;");}
		  |RETURN expr ';'	{add_kanonas("returnstmt","RETURN expr ;");}
		  ;

%%

/*error function for yacc*/
int yyerror (char* yaccProvideMessage){

	fprintf(stderr, "%s:error at line %d, before token: %s\n", yaccProvideMessage, yylineno, yytext);
	fprintf(stderr, "INPUT NOT VALID\n");
	return 0;
}

/*Function to add grammar rules to the list of grammar rules for later printing*/
void add_kanonas(const char* rule_type,const char* exact_rule){

	struct grammar_rules* new_node = malloc(sizeof(struct grammar_rules));
	new_node->next = NULL;
	new_node->rule_type =(char*) malloc((strlen(rule_type)+ 1 )*sizeof(char));
	new_node->exact_rule = (char*)malloc((strlen(exact_rule) + 1)*sizeof(char));
	strcpy(new_node->rule_type,rule_type);
	strcpy(new_node->exact_rule,exact_rule);

	if(grammar_head == NULL){
		grammar_head = new_node;
		current_grammar_node = new_node;
		return;
	}

	current_grammar_node->next = new_node;
	current_grammar_node = new_node;
	return;
}

void print_grammar_list(void){

	struct grammar_rules* current = grammar_head;
	while(current != NULL){
	
		fprintf(stdout,"Grammar rule of %s: %s\n",current->rule_type,current->exact_rule);

		current = current->next;
	}

	return;
}

int main(int argc, char** argv){

	
	if (argc < 2) {
		fprintf(stderr, "Using file for input %s <input file> [output file]\n", argv[0]);
		return 1;
	    }

	    // Open input file
	    if (!(yyin = fopen(argv[1], "r"))) {
		fprintf(stderr, "Cannot read file: %s\n", argv[1]);
		return 1;
	    }

	    // Open output file if provided, otherwise use stdout
	    FILE *output = (argc >= 3) ? fopen(argv[2], "w") : stdout;
	    if (argc >= 3 && !output) {
		fprintf(stderr, "Cannot write to file: %s\n", argv[2]);
		fclose(yyin);
		return 1;
	}


	/*initializes the symtable and inserts libfuncs*/
	oSymTable = SymTable_init();

	grammar_head = NULL;
	current_grammar_node = NULL;



	/*yyparse calls yylex */
	yyparse();

	
	print_grammar_list();
	SymTable_print_by_scope(oSymTable, output);


	// Close files
	if(yyin){
	    fclose(yyin);
	    if (output != stdout) {
		fclose(output);
	    }

	}
	return 0;
}


