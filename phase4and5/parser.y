 %{

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "symtable.h"
#include "include/ir.h"
#include "include/backpatch.h"
#include "target_codegen.h"

#include <exception>
#include <string>

int yyerror (const char* yaccProvideMessage);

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
int semantic_errors = 0;
char dflt_name[] = "$_ "; //default func name 

SymTable_T *oSymTable;

/*---------- For phase 2 ---------- */

#define FUNC_STACK_MAX 128
static int func_base_stack[FUNC_STACK_MAX];
static int func_top = -1;

/* skip-over jump emitted before each funcstart, patched to the call site after funcend */
static unsigned func_skip_stack[FUNC_STACK_MAX];
static int func_skip_top = -1;

/* each function sees a different scope*/
static int in_function(void){ return func_top >= 0; }
static int cur_func_base_scope(void){ return func_base_stack[func_top]; }

/* current function symbol, restored correctly across nested functions */
static Binding* current_function_node = NULL;
static Binding* func_symbol_stack[FUNC_STACK_MAX];
static int func_loop_depth_stack[FUNC_STACK_MAX];
static int loop_depth = 0;

typedef struct ifprefix_t {
    QuadNo true_jump;
    QuadNo false_jump;
} ifprefix_t;

typedef struct whileprefix_t {
    QuadNo test_label;
    QuadNo true_jump;
    QuadNo false_jump;
} whileprefix_t;

typedef struct forprefix_t {
    QuadNo test_label;
    QuadNo true_jump;
    QuadNo false_jump;
} forprefix_t;

/* for debugging (not correctness)*/
static void semerror(const char* msg, const char* name){
    semantic_errors++;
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
    ++func_top;
    func_base_stack[func_top] = scope;
    func_symbol_stack[func_top] = current_function_node;
    func_loop_depth_stack[func_top] = loop_depth;
    loop_depth = 0;
    enter_function();
    FunctionFlag = 1; /* tells block '{' to not increment the scope */
}

/* remove scope after function ends*/
static void leave_function_scope(void){
    exit_function();
    if (func_top >= 0) {
        loop_depth = func_loop_depth_stack[func_top];
        func_symbol_stack[func_top] = NULL;
        func_top--;
    }
    current_function_node = (func_top >= 0) ? func_symbol_stack[func_top] : NULL;
}

/* enter a normal block scope: '{' */
static void enter_block_scope(void){
    if (FunctionFlag) {
	//if function flag just consume the flag and return
        FunctionFlag = 0;
	enter_function_locals();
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
    if (name_collides_with_active_function(name)) {
        semerror("cannot shadow active function", name);
        return NULL;
    }
    scopespace_t sp =currscopespace();
    TYPE t;

    if (sp == scopespace_t::program_var)      t = GLOBAL_VAR;
    else if (sp == scopespace_t::function_local) t = LOCAL_VAR;
    else                                      t = FORMAL;

    Binding* b = SymTable_insert(oSymTable, name, t, (unsigned int)yylineno, scope, 1);
    if (!b) return NULL;    
    b->space = (unsigned)sp;
    b->offset = currscopeoffset();
    b->isTemp = 0;
    incurrscopeoffset();

    return b;
   }

static stmt_t* make_stmt_info(void){
    return new stmt_t();
}

static stmt_t* merge_stmt_info(stmt_t* first, stmt_t* second){
    stmt_t* out = make_stmt_info();
    if (first) {
        out->breaklist = merge(out->breaklist, first->breaklist);
        out->continuelist = merge(out->continuelist, first->continuelist);
    }
    if (second) {
        out->breaklist = merge(out->breaklist, second->breaklist);
        out->continuelist = merge(out->continuelist, second->continuelist);
    }
    return out;
}

static ExprPtr normalize_condition_expr(ExprPtr e){
    if (!e) return newexpr_constbool(false);
    // Materialize deferred boolexpr (from AND/OR/NOT/relop) before using in if_eq
    if (e->type == expr_t::boolexpr_e &&
        (!e->truelist.empty() || !e->falselist.empty())) {
        return ir_materialize_bool(e, (unsigned)yylineno);
    }
    ExprPtr cond = emit_iftableitem(e);
    return cond ? cond : newexpr_constbool(false);
}

static ifprefix_t* make_ifprefix_info(ExprPtr cond, unsigned line){
    ifprefix_t* info = new ifprefix_t();
    ExprPtr test = normalize_condition_expr(cond);

    info->true_jump = nextquad();
    emit(iopcode::if_eq, test, newexpr_constbool(true), NULL, std::nullopt, line);

    info->false_jump = nextquad();
    emit(iopcode::jump, NULL, NULL, NULL, std::nullopt, line);
    return info;
}

static whileprefix_t* make_whileprefix_info(QuadNo test_label, ExprPtr cond, unsigned line){
    whileprefix_t* info = new whileprefix_t();
    ExprPtr test = normalize_condition_expr(cond);

    info->test_label = test_label;
    info->true_jump = nextquad();
    emit(iopcode::if_eq, test, newexpr_constbool(true), NULL, std::nullopt, line);

    info->false_jump = nextquad();
    emit(iopcode::jump, NULL, NULL, NULL, std::nullopt, line);
    return info;
}

static forprefix_t* make_forprefix_info(QuadNo test_label, ExprPtr cond, unsigned line){
    forprefix_t* info = new forprefix_t();
    ExprPtr test = normalize_condition_expr(cond);

    info->test_label = test_label;
    info->true_jump = nextquad();
    emit(iopcode::if_eq, test, newexpr_constbool(true), NULL, std::nullopt, line);

    info->false_jump = nextquad();
    emit(iopcode::jump, NULL, NULL, NULL, std::nullopt, line);
    return info;
}
%}

%defines "parser.h"

%code requires {
#include "include/ir.h"

typedef struct ifprefix_t ifprefix_t;
typedef struct whileprefix_t whileprefix_t;
typedef struct forprefix_t forprefix_t;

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
    ExprPtr exprVal;
    char*  stringValue;
    int    intValue;
    double realValue; 
    ExprList* exprList;
    IndexedElemInfo* indexedElem;
    IndexedList* indexedList;
    CallSuffixInfo* callSuffix;
    stmt_t* stmtVal;
    ifprefix_t* ifPrefix;
    whileprefix_t* whilePrefix;
    forprefix_t* forPrefix;
    int elseJump;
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
// phase 3 changed from %type <sym> lvalue to 
%type <exprVal> expr term primary lvalue member assignexpr call objectdef const funcdef
%type <exprList> elist expressions
%type <callSuffix> callsuffix normcall methodcall
%type <indexedElem> indexedelem
%type <indexedList> indexed indexs
%type <stmtVal> statements stmt block ifstmt whilestmt forstmt returnstmt
%type <intValue> M
%type <elseJump> elseprefix
%type <ifPrefix> ifprefix
%type <whilePrefix> whileprefix
%type <forPrefix> forprefix

/*Precedence of operators lower -> higher*/
%right '='
%nonassoc LOWER_THAN_ELSE
%nonassoc ELSE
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
		: 	/*empty so statements can end at some point*/{
			$$ = make_stmt_info();
		}
		|	statements stmt {
			$$ = merge_stmt_info($1, $2);
		}
		  ;

stmt: expr ';'	{
			add_kanonas("stmt","expr ;");
			/* Force materialization of deferred boolexprs so any unpatched
			   truelist/falselist gets resolved. */
			if ($1 && $1->type == expr_t::boolexpr_e &&
			    (!$1->truelist.empty() || !$1->falselist.empty())) {
				(void)ir_materialize_bool($1, (unsigned)yylineno);
			}
			$$ = make_stmt_info();
		}
		|	ifstmt		{
			add_kanonas("stmt","ifstmt");
			$$ = $1;
		}
		|	whilestmt	{
			add_kanonas("stmt","whilestmt");
			$$ = $1;
		}
		|	forstmt		{
			add_kanonas("stmt","forstmt");
			$$ = $1;
		}
		|	returnstmt	{
			add_kanonas("stmt","returnstmt");
			$$ = $1;
		}
		|	BREAK ';'	{
			add_kanonas("stmt","BREAK ;");
			$$ = make_stmt_info();
			if (loop_depth <= 0) {
				semerror("break outside loop", NULL);
			} else {
				QuadNo q = nextquad();
				emit(iopcode::jump, NULL, NULL, NULL, std::nullopt, (unsigned)yylineno);
				$$->breaklist = makelist(q);
			}
		}
		|	CONTINUE ';'	{
			add_kanonas("stmt","CONTINUE ;");
			$$ = make_stmt_info();
			if (loop_depth <= 0) {
				semerror("continue outside loop", NULL);
			} else {
				QuadNo q = nextquad();
				emit(iopcode::jump, NULL, NULL, NULL, std::nullopt, (unsigned)yylineno);
				$$->continuelist = makelist(q);
			}
		}
		|	block		{
			add_kanonas("stmt","block");
			$$ = $1;
		}
		|	funcdef		{
			add_kanonas("stmt","funcdef");
			$$ = make_stmt_info();
		}
		|	';'	{
			add_kanonas("stmt",";");
			$$ = make_stmt_info();
		}
		;


expr: assignexpr	{
    			add_kanonas("expr","assignexpr");
			$$ = $1;
			}
		|expr '+' expr	{
			add_kanonas("expr","expr + expr");
			$$ = make_arith_expr(iopcode::add, $1, $3, (unsigned)yylineno);
			if (!$$) semerror("illegal arithmetic expression", NULL);
			}
		|expr '-' expr  {
			add_kanonas("expr","expr - expr");	
			$$ = make_arith_expr(iopcode::sub, $1, $3, (unsigned)yylineno);
			if (!$$) semerror("illegal arithmetic expression", NULL);
			}
		|expr '*' expr 	{
			add_kanonas("expr","expr * expr");
			$$ = make_arith_expr(iopcode::mul, $1, $3, (unsigned)yylineno);
			if (!$$) semerror("illegal arithmetic expression", NULL);
			}
		|expr '/' expr 	{
			add_kanonas("expr","expr / expr");
			$$ = make_arith_expr(iopcode::div_, $1, $3, (unsigned)yylineno);
			if (!$$) semerror("illegal arithmetic expression", NULL);
			}
		|expr '%' expr 	{
			add_kanonas("expr","expr % expr");
			$$ = make_arith_expr(iopcode::mod, $1, $3, (unsigned)yylineno);
			if (!$$) semerror("illegal arithmetic expression", NULL);
			}
		| expr GREATER expr {
			add_kanonas("expr","expr GREATER expr");
			$$ = make_relop_expr(iopcode::if_greater, $1, $3, (unsigned)yylineno);
			}
		| expr GREATER_EQUAL expr {
			add_kanonas("expr","expr GREATER_EQUAL expr");
			$$ = make_relop_expr(iopcode::if_greatereq, $1, $3, (unsigned)yylineno);
		}
		| expr LESS expr {
			add_kanonas("expr","expr LESS expr");
			$$ = make_relop_expr(iopcode::if_less, $1, $3, (unsigned)yylineno);
		}
		| expr LESS_EQUAL expr {
			add_kanonas("expr","expr LESS_EQUAL expr");
			$$ = make_relop_expr(iopcode::if_lesseq, $1, $3, (unsigned)yylineno);
		}
		| expr EQUAL expr {
			add_kanonas("expr","expr EQUAL expr");
			$$ = make_relop_expr(iopcode::if_eq, $1, $3, (unsigned)yylineno);
		}
		| expr NOT_EQUAL expr {
			add_kanonas("expr","expr NOT_EQUAL expr");
			$$ = make_relop_expr(iopcode::if_noteq, $1, $3, (unsigned)yylineno);
		}
		| expr AND
		  {
			/* Mid-rule: emit short-circuit test BEFORE rhs is parsed so that
			   rhs quads come after our jump and are truly skipped at runtime. */
			$<exprVal>$ = emit_and_shortcircuit($1, (unsigned)yylineno);
		  }
		  expr %prec AND {
			add_kanonas("expr","expr AND expr");
			$$ = finish_and_expr($<exprVal>3, $4, (unsigned)yylineno);
		}
		| expr OR
		  {
			$<exprVal>$ = emit_or_shortcircuit($1, (unsigned)yylineno);
		  }
		  expr %prec OR {
			add_kanonas("expr","expr OR expr");
			$$ = finish_or_expr($<exprVal>3, $4, (unsigned)yylineno);
		}
		|term	{
			add_kanonas("expr","term");
			$$ = $1;
			}
		;
term: '(' expr ')' {
			add_kanonas("term","( expr )");
			$$ = $2;
		}
		| '-' expr %prec UMINUS {
			add_kanonas("term","- expr");
			$$ = make_uminus_expr($2, (unsigned)yylineno);
			if (!$$) semerror("illegal arithmetic expression", NULL);
		}
		| NOT expr {
			add_kanonas("term","NOT expr");
			$$ = make_not_expr($2, (unsigned)yylineno);
		}
		| DOUBLE_PLUS lvalue {
			add_kanonas("term","DOUBLE_PLUS lvalue");
			$$ = make_preinc_expr($2, (unsigned)yylineno);
			if (!$$) semerror("illegal ++ operand", NULL);
		}
		| lvalue DOUBLE_PLUS {
			add_kanonas("term","lvalue DOUBLE_PLUS");
			$$ = make_postinc_expr($1, (unsigned)yylineno);
			if (!$$) semerror("illegal ++ operand", NULL);
		}
		| DOUBLE_MINUS lvalue {
			add_kanonas("term","DOUBLE_MINUS lvalue");
			$$ = make_predec_expr($2, (unsigned)yylineno);
			if (!$$) semerror("illegal -- operand", NULL);
		}
		| lvalue DOUBLE_MINUS {
			add_kanonas("term","lvalue DOUBLE_MINUS");
			$$ = make_postdec_expr($1, (unsigned)yylineno);
			if (!$$) semerror("illegal -- operand", NULL);
		}
		| primary {
			add_kanonas("term","primary");
			$$ = $1;
		}
;

assignexpr: lvalue'='expr{
			add_kanonas("assignexpr","lvalue = expr");
			if ($1 && ($1->type == expr_t::programfunc_e || $1->type == expr_t::libraryfunc_e || ($1->sym && ($1->sym->type == USERFUNC || $1->sym->type == LIBFUNC))))
				semerror("cannot assign to function", $1->sym ? $1->sym->name : NULL);
			$$ = make_assignexpr($1, $3, (unsigned)yylineno);
			/*if ($1 && $1->sym && ($1->sym->type == USERFUNC || $1->sym->type == LIBFUNC)) {
				semerror("function used as l-value", $1->sym->name);
				$$ = $1;
			} else if (is_tableitem($1)) {
				emit(iopcode::tablesetelem, $1->index, $3, emit_iftableitem($1->table), std::nullopt, (unsigned)yylineno);
				$$ = $1;
			} else {
				emit(iopcode::assign, $3, NULL, $1, std::nullopt, (unsigned)yylineno);
				$$ = $1;
			}*/
		}
		; 

primary: lvalue	{
       			add_kanonas("primary","lvalue");
			$$ = emit_iftableitem($1);
		}
	   	|call	{
			add_kanonas("primary","call");
			$$ = $1;
			}
		|objectdef	{
			add_kanonas("primary","objectdef");
			$$ = $1;
			}
		|'('funcdef')'	{
			add_kanonas("primary","( funcdef )");
			$$ = $2;
			}
		|const	{
			add_kanonas("primary","const");
			$$ = $1;
			}
		;

lvalue:		ID{
			add_kanonas("lvalue","ID");
			const char* name = $1->content;
			Binding* b = lookup_visible_id(name);
			if (!b) {
				/* not found -> auto-declare variable in this scope */
				b = create_variable_here(name);
			}
			$$ = b ? lvalue_expr(b) : NULL ; /*may be NULL idk*/
		}
	  	|LOCAL ID{
			add_kanonas("lvalue","LOCAL ID");
			const char* name = $2->content;
			/* local: only current scope lookup */
			Binding* b = SymTable_lookup_in_scope(oSymTable, name, scope, 1);
			if (b && (b->type == USERFUNC || b->type == LIBFUNC)) {
				semerror("LOCAL cannot name a function", name);
				$$ = NULL;
			} else {
				if (!b) b = create_variable_here(name);
				$$ = b ? lvalue_expr(b) : NULL;
			}
		}
		|DOUBLE_COLON ID{
			add_kanonas("lvalue","DOUBLE_COLON ID");
			const char* name = $2->content;
			Binding* b = SymTable_lookup_global(oSymTable, name, 1);
			if (!b) {
			    semerror("global identifier not found", name);
			}
			$$ = b ? lvalue_expr(b) : NULL;
		}
		|member{
			/* we can't represent access this lvalue as a binding, so $$=NULL*/
			add_kanonas("lvalue","member");
			$$ = $1;
			//This is phase 2$$ = NULL; 
		}
		;

member: lvalue '.' ID	{
      			add_kanonas("member","lvalue . ID");
      			ExprPtr base = emit_iftableitem($1);
			$$ = newexpr(expr_t::tableitem_e);
			$$->table = base;
			$$->index = newexpr_conststring($3->content);
			}
	  	|lvalue '[' expr ']'{
			add_kanonas("member","lvalue[ expr ]");
			ExprPtr base = emit_iftableitem($1);
			$$ = newexpr(expr_t::tableitem_e);
			$$->table = base;
			$$->index = $3;
			}
		|call '.' ID	{
			add_kanonas("member","call . ID");
			ExprPtr base = emit_iftableitem($1);
			$$ = newexpr(expr_t::tableitem_e);
			$$->table = base;
			$$->index = newexpr_conststring($3->content);
		}
		|call '[' expr ']'{
			add_kanonas("member","call [ expr ]");
			ExprPtr base = emit_iftableitem($1);
			$$ = newexpr(expr_t::tableitem_e);
			$$->table = base;
			$$->index = $3;
		}
		;

call: call '(' elist ')' {
    			add_kanonas("call","call ( elist )");
			$$ = apply_callsuffix($1, make_normcall($3), (unsigned)yylineno);
		}
		|lvalue callsuffix {
			add_kanonas("call","lvalue callsufix");
			$$ = apply_callsuffix($1, $2, (unsigned)yylineno);
		}
		|'(' funcdef ')' '(' elist ')'	{
			add_kanonas("call","( funcdef ) ( elist)");
			$$ = apply_callsuffix($2, make_normcall($5), (unsigned)yylineno);
		}
		;

callsuffix: normcall	{
			add_kanonas("callsufix","normcall");
			$$ = $1;
		}
		|methodcall 	{
			add_kanonas("callsufix","methodcall");
			$$ = $1;
		}
		;

normcall:'(' elist ')'	{
			add_kanonas("normcall","( elsit )");
			$$ = make_normcall($2);
		}
		;

methodcall: DOTS ID '(' elist ')' {
	  		add_kanonas("methodcall","DOTS ID ( elist )");
			$$ = make_methodcall($2->content, $4);
			}
		;

elist:	expr expressions {
     			add_kanonas("elist","expr expressions");
			$$ = make_expr_list();
			exprlist_append($$, $1);
			exprlist_extend($$, $2);
		}
	 	| {
			add_kanonas("elist","");
			$$ = make_expr_list();
		}
		;

expressions: expressions ',' expr {
			add_kanonas("esxpressions"," expressions , expr");
			$$ = $1;
			exprlist_append($$, $3);
		}
		| {
			add_kanonas("esxpressions","");
			$$ = make_expr_list();
		}
		;

objectdef:	'[' elist ']' {
			add_kanonas("objectdef","[ elist ]");
			$$ = make_objectdef_list($2, (unsigned)yylineno);
		}
		| '[' indexed ']' {
			add_kanonas("objectdef","[ indexed ] ");
			$$ = make_objectdef_indexed($2, (unsigned)yylineno);
		}
		;

indexed: indexedelem indexs {
			add_kanonas("indexed"," indexedelem indexs");
			$$ = make_indexed_list();
			indexedlist_append($$, $1);
			indexedlist_extend($$, $2);
		}
   		;

indexs:	indexs ',' indexedelem	{
			add_kanonas("indexs","indexs , indexedelems");
			$$ = $1;
			indexedlist_append($$, $3);}
	  	| {
			add_kanonas("indexs","");
			$$ = make_indexed_list();
		}
		;

indexedelem: '{' expr ':' expr '}' {
			add_kanonas("indexedelem","{ expr : expr }");
			$$ = make_indexed_elem($2, $4);
		}
		;

block: 		'{' { enter_block_scope();}
     		statements 
		'}' {
		     add_kanonas("block","[ statements* ]");
		     $$ = $3;
		     exit_any_scope();
		}
	 	;

funcdef: 	FUNCTION
       		'('{/*anonymous function: create unique name and enter function scope*/
			char buff[64];
			snprintf(buff, sizeof(buff), "$%d",i++);
			if(SymTable_is_libfunc_name(oSymTable, buff)) semerror("internal name collides (should not happen)",buff);

			/* skip-over jump: lets normal execution skip past the function body */
			func_skip_stack[++func_skip_top] = nextquad();
			emit(iopcode::jump, NULL, NULL, NULL, std::nullopt, (unsigned)yylineno);

			current_function_node = SymTable_insert(oSymTable,buff,USERFUNC, (unsigned int)yylineno,scope,1);
			if (current_function_node) {
				current_function_node->iaddress = nextquad();
				emit(iopcode::funcstart, NULL, NULL, lvalue_expr(current_function_node),
				std::nullopt, (unsigned)yylineno);
			}
			enter_function_scope();
		}
		idlist
		')'
		block	{
		add_kanonas("funcdef"," FUNCTION ( idlist ) block");
		if (current_function_node) {
			current_function_node->totalLocals = functionlocalsoffset();
			patch_return_jumps(nextquad());   /* patch all return jumps to funcend */
			emit(iopcode::funcend, NULL, NULL, lvalue_expr(current_function_node),
			std::nullopt, (unsigned)yylineno);
			patchlabel(func_skip_stack[func_skip_top--], nextquad()); /* patch skip-over to call site */
		}
		$$ = current_function_node ? lvalue_expr(current_function_node) : NULL;
		leave_function_scope();
		}
		| FUNCTION ID
		'(' {/* named function: insert in current scope, then enter function scope */
          		const char* fname = $2->content;
			/* skip-over jump: lets normal execution skip past the function body */
			func_skip_stack[++func_skip_top] = nextquad();
			emit(iopcode::jump, NULL, NULL, NULL, std::nullopt, (unsigned)yylineno);
			if (SymTable_is_libfunc_name(oSymTable, fname)) {
				semerror("cannot define function with library name", fname);
        			current_function_node = NULL;
			} else {
				/* same-scope collision check */
				Binding* same = SymTable_lookup_in_scope(oSymTable, fname, scope, 1);
				if (same){
					semerror("redefinition in same scope",fname);
					current_function_node = NULL;
				}else{
					current_function_node = SymTable_insert(oSymTable, fname, USERFUNC, (unsigned int)yylineno, scope, 1);
					if (current_function_node) {
                				current_function_node->iaddress = nextquad();
                				emit(iopcode::funcstart, NULL, NULL, lvalue_expr(current_function_node),std::nullopt, (unsigned)yylineno);
					}
				}
			}
			enter_function_scope();
		}
		idlist ')'
		block  {
			add_kanonas("funcdef","FUNCTION ID ( idlist ) block");
			if (current_function_node) {
				current_function_node->totalLocals = functionlocalsoffset();
				patch_return_jumps(nextquad());   /* patch all return jumps to funcend */
				emit(iopcode::funcend, NULL, NULL, lvalue_expr(current_function_node),std::nullopt, (unsigned)yylineno);
				patchlabel(func_skip_stack[func_skip_top--], nextquad()); /* patch skip-over to call site */
			}
			$$ = current_function_node ? lvalue_expr(current_function_node) : NULL;
			leave_function_scope();
		}
		;

const: NUMBER 	{
     			add_kanonas("const","NUMBER");
			$$ = newexpr_constnum(strtod($1->content,NULL));
		}
		|STRING	{
			add_kanonas("const","STRING");
			$$ = newexpr_conststring($1->content);
		}
		|NIL	{
			add_kanonas("const","NIL");
			$$ = newexpr_nil();
			}
		|TRUE	{
			add_kanonas("const","TRUE");
			$$ = newexpr_constbool(true);
			}
		|FALSE	{
			add_kanonas("const","FALSE");
			$$ = newexpr_constbool(false);
			}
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
					Binding* b = SymTable_insert(oSymTable, arg, FORMAL, (unsigned int)yylineno, scope, 1);
					if (b) {
						b->space = (unsigned)scopespace_t::formal_arg;
						b->offset = currscopeoffset();
						b->isTemp = 0;
						incurrscopeoffset();
					}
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
							Binding* b = SymTable_insert(oSymTable, arg, FORMAL, (unsigned int)yylineno, scope, 1);
							if (b) {
								b->space = (unsigned)scopespace_t::formal_arg; 
								b->offset = currscopeoffset();
								b->isTemp = 0;
								incurrscopeoffset();
							}
							if (current_function_node) SymTable_insert_arg(current_function_node, arg);
						}
					}
				}
	 	|{add_kanonas("idies","");}
		;

M:		/* empty */ {
			$$ = (int)nextquad();
		}
		;

ifprefix:	IF '(' expr ')' {
			$$ = make_ifprefix_info($3, (unsigned)yylineno);
		}
		;

elseprefix:	ELSE {
			$$ = (int)nextquad();
			emit(iopcode::jump, NULL, NULL, NULL, std::nullopt, (unsigned)yylineno);
		}
		;

whileprefix:	WHILE M '(' expr ')' {
			loop_depth++;
			$$ = make_whileprefix_info((QuadNo)$2, $4, (unsigned)yylineno);
		}
		;

forprefix:	FOR '(' elist ';' M expr ';' {
			loop_depth++;
			$$ = make_forprefix_info((QuadNo)$5, $6, (unsigned)yylineno);
		}
		;

ifstmt: ifprefix M stmt %prec LOWER_THAN_ELSE {
			QuadNo exit_label;
			add_kanonas("ifstmt","IF ( expr ) stmt");
			patchlabel($1->true_jump, (QuadNo)$2);
			exit_label = nextquad();
			patchlabel($1->false_jump, exit_label);
			$$ = $3;
		}
	  	| ifprefix M stmt elseprefix M stmt 	{
			QuadNo exit_label;
			add_kanonas("ifstmt","IF ( expr ) stmt ELSE stmt");
			patchlabel($1->true_jump, (QuadNo)$2);
			patchlabel($1->false_jump, (QuadNo)$5);
			exit_label = nextquad();
			patchlabel((QuadNo)$4, exit_label);
			$$ = merge_stmt_info($3, $6);
		}
	  	;


whilestmt: whileprefix M stmt	{
			QuadNo exit_label;
			add_kanonas("whilestmt","WHILE ( expr ) stmt");
			patchlabel($1->true_jump, (QuadNo)$2);
			backpatch($3->continuelist, $1->test_label);
			emit(iopcode::jump, NULL, NULL, NULL, $1->test_label, (unsigned)yylineno);
			exit_label = nextquad();
			patchlabel($1->false_jump, exit_label);
			backpatch($3->breaklist, exit_label);
			$$ = make_stmt_info();
			if (loop_depth > 0) loop_depth--;
		}
	  	;

forstmt: forprefix M elist ')' {
			emit(iopcode::jump, NULL, NULL, NULL, $1->test_label, (unsigned)yylineno);
		} M stmt {
       						QuadNo exit_label;
       						add_kanonas("forstmt"," FOR ( elist ; expr ; elist ) stmt");
							patchlabel($1->true_jump, (QuadNo)$6);
							backpatch($7->continuelist, (QuadNo)$2);
							emit(iopcode::jump, NULL, NULL, NULL, (QuadNo)$2, (unsigned)yylineno);
							exit_label = nextquad();
							patchlabel($1->false_jump, exit_label);
							backpatch($7->breaklist, exit_label);
							$$ = make_stmt_info();
							if (loop_depth > 0) loop_depth--;
						}
	   ;

returnstmt: RETURN ';'	{
	  	add_kanonas("returnstmt","RETURN ;");
		if (!in_function()) semerror("return outside function", NULL);
		else emit_return_stmt(NULL,(unsigned)yylineno);
		$$ = make_stmt_info();
		}
		|RETURN expr ';'{
		add_kanonas("returnstmt","RETURN expr ;");
		if (!in_function()) semerror("return outside function", NULL);
		else emit_return_stmt($2,(unsigned)yylineno);
		$$ = make_stmt_info();
		}
		;

%%

/*error function for yacc*/
int yyerror (const char* yaccProvideMessage){

	fprintf(stderr, "%s:error at line %d, before token: %s\n", yaccProvideMessage, yylineno, yytext);
	fprintf(stderr, "INPUT NOT VALID\n");
	return 0;
}

/*Function to add grammar rules to the list of grammar rules for later printing*/
void add_kanonas(const char* rule_type,const char* exact_rule){

	struct grammar_rules* new_node = (struct grammar_rules*)malloc(sizeof(struct grammar_rules));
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
	ir_bind_context(oSymTable, &scope,&yylineno);

	grammar_head = NULL;
	current_grammar_node = NULL;



	/*yyparse calls yylex */
	int result = yyparse();
	if(result == 0 && semantic_errors == 0){
		print_quads("quads.txt");
		try {
			TargetCodeGenerator target;
			target.generate_all(get_quads(), programvarsoffset());
			std::string base = argv[1];
			std::size_t dot = base.find_last_of('.');
			if (dot != std::string::npos) base = base.substr(0, dot);
			target.write_text(base + ".tcode");
			target.write_binary(base + ".abc");
		} catch (const std::exception& e) {
			fprintf(stderr, "TARGET CODE ERROR: %s\n", e.what());
		}
	}

	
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
