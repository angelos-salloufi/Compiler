%{

//DEBUG print define 
#define DEBUG 0

#if DEBUG
	#define DEBUG_PRINT(...) do { \
		fprintf(stderr, "DEBUG: "); \
		fprintf(stderr, __VA_ARGS__); \
		fprintf(stderr, "\n"); \
	} while (0)
#else
	#define DEBUG_PRINT(...) do {} while (0)
#endif


#include <stdlib.h>
#include <string.h>
#include "symtable.h"
#include "parser.h"
/*#include "tokens_macros.h"*/

extern FILE *yyin, *yyout;
extern int yylineno;
static alpha_token_t* newtok(void){

	alpha_token_t* t = (alpha_token_t*)calloc(1,sizeof(alpha_token_t));
	t->numline = (unsigned int)yylineno;
	return t;
}

void put_content_type(struct alpha_token_t* token,const char* content,const  char* type,const char* specific_type, const char* extra);
void process_escape_characters(char* str);

#define YY_DECL int yylex(void)

/*stack API for block comments*/
struct block_comment_node{
	
	int starting_line;
	struct block_comment_node* next;
};
struct block_comment_node* Top = NULL;
int push_block_comment(int starting_line);
int pop_block_comment(void);

%}


/*Flex options*/
%option noyywrap
%option yylineno
%option nounput
%x COMMENT INCLUDE
%x STR 

/*Flex macros*/

/*keywords*/
if		"if"
else		"else"
while 		"while"
for		"for"
function 	"function"
return		"return"
break		"break"
continue	"continue"
and		"and"
not		"not"
or		"or"
local		"local"
true		"true"
false		"false"
nil		"nil"

/*Operators*/
assignment	"="
add		"\+"
minus		"-"
mult		"\*"
divide		"/"
mod		"%"
equal		"=="
unequal		"!="
plus_plus	"\+\+"
minus_minus 	"--"
greater		">"
not_greater	"<"
greater_eq	">="
not_great_eq	"<="

/*punctuation*/
left_brace	"\{"
right_brace	"\}"
left_squar_bra	"\["
right_squar_bra	"\]"
left_pare	"\("
right_pare 	"\)"
semicolon 	";"
comma		","
colon		":"
double_colon	"::"
dot		"\."
double_dot	"\.\."

/*int and real number constants*/
int_constant	[0-9]+
real_constant	[0-9]+\.[0-9]+

illegal_id	"_"[a-zA-Z][a-zA-Z_0-9]*

/*identifiers*/
id		[a-zA-Z][a-zA-Z_0-9]*

/*escaped characters must be translated to relevant characters*/

string		\"([^\"\\]|\\.)*\"

line_comment 	"//"[^\n]*

ignore_spaces 	[ \t\n\r]+

%%

\"          { 
             BEGIN(STR);
             //comment_start_line = yylineno;  
             yymore();
            }

<STR>{
  \" {
    char* content = strdup(yytext);
    process_escape_characters(content);
    yylval.tok = newtok();
    put_content_type(yylval.tok, content, "STRING", content, "char*");
    free(content);
    BEGIN(INITIAL);
    return STRING;
  }
  
  \n {
    yymore();
  }
  
  \\\" {
    yymore();
  }
  
  \\. {
    yymore();  // Handle all other escape sequences
  }
  
  . {
    yymore();
  }
  
  <<EOF>> {
    fprintf(stderr, "Error: Unterminated string in line %d\n", yylineno/*comment_start_line*/);
    return 0;
  }
}


{line_comment}		{ /* skip line comments */ }

"/*"            { 
			push_block_comment(yylineno);
			//comment_start_line = yylineno;
                     	BEGIN(COMMENT);

                 }  // Start of multiline comment
<COMMENT>"/*"		{
			DEBUG_PRINT("called push from COMMENT state");
			push_block_comment(yylineno);
			}
<COMMENT>"*/"       {	//this for a valid */ 
                        
			int comment_start  = pop_block_comment();

			//if pop fails cause of muliple */ */ */ */ */ ...
			if(comment_start == -1){
				fprintf(stderr,"Error: terminating comment that doesn't start at line %d\n",yylineno);

			}


			char line_info[100];
			//if we are not inside a comment
			if(Top == NULL){
				BEGIN(INITIAL);
				snprintf(line_info, sizeof(line_info), "Recognized block comment, line %d to %d",comment_start, yylineno);
			}else{
				snprintf(line_info, sizeof(line_info), "Recognized nested block comment, line %d to %d",comment_start, yylineno);
			}

			/* For parsing, comments are ignored. Don't return anything*/
		}

<COMMENT>[^/*]+       	{} /* skip everything that isn't / or * */
<COMMENT>[/*] 		{} /* skip any lone / or * */
<COMMENT><<EOF>>       {
			
			fprintf(stderr, "Error: Unterminated comment\n");
			return 0; }



{int_constant} 		{
			yylval.tok = newtok();
			put_content_type(yylval.tok,yytext,"CONST_INT",yytext,"integer");
			return NUMBER;}
{real_constant} 	{
			yylval.tok = newtok();
			put_content_type(yylval.tok,yytext,"CONST_FLOAT",yytext,"float");
			return NUMBER;}


{if} 		{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"KEYWORD","IF","enumerated");
		return IF;}
{else} 		{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"KEYWORD","ELSE","enumerated");
		return ELSE;}
{while} 	{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"KEYWORD","WHILE","enumerated");
		return WHILE;}
{for} 		{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"KEYWORD","FOR","enumerated");
		return FOR;}
{function} 	{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"KEYWORD","FUNCTION","enumerated");
		return FUNCTION;}
{return} 	{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"KEYWORDS","RETURN","enumerated");
		return RETURN;}
{break} 	{
		yylval.tok = newtok(); 
		put_content_type(yylval.tok,yytext,"KEYWORD","BREAK","enumerated");
		return BREAK;}
{continue} 	{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"KEYWORD","CONTINUE","enumerated");

		return CONTINUE;}
{and} 		{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"KEYWORD","AND","enumerated");
		return AND;}
{not} 		{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"KEYWORD","NOT","enumerated");
		return NOT;}
{or} 		{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"KEYWORD","OR","enumerated");
		return OR;}
{local} 	{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"KEYWORD","LOCAL","enumerated");
		return LOCAL;}
{true} 		{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"KEYWORD","TRUE","enumerated");
		return TRUE;}
{false} 	{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"KEYWORD","FALSE","enumerated");
		return FALSE;}
{nil}	 	{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"KEYWORD","NIL","enumerated");
		return NIL;}


{assignment} 	{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"OPERATOR","ASSIGNMENT","enumerated" );
		return '=';}
{add} 		{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"OPERATOR","PLUS","enumerated" );
		return '+';}
{minus} 	{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"OPERATOR","MINUS","enumerated" );
		return '-';}
{mult} 		{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"OPERATOR","ASTERISK","enumerated" );
		return '*';}
{divide} 	{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"OPERATOR","SLASH","enumerated" );
		return '/';}
{mod} 		{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"OPERATOR","PERCENT","enumerated" );
		return '%';}
{equal} 	{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"OPERATOR","EQUALITY","enumerated" );
		return EQUAL;}
{unequal} 	{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"OPERATOR","UNEQUALITY","enumerated" );
		return NOT_EQUAL;}
{plus_plus} 	{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"OPERATOR","PLUS PLUS","enumerated");
		return DOUBLE_PLUS;}
{minus_minus} 	{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"OPERATOR","MINUS MINUS","enumerated" );
		return DOUBLE_MINUS;}
{greater} 	{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"OPERATOR","GREATER THAN","enumerated" );
		return GREATER;}
{not_greater} 	{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"OPERATOR","LESS THAN","enumerated" );
		return LESS;}
{greater_eq} 	{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"OPERATOR","GREATER EQUAL","enumerated" );
		return GREATER_EQUAL;}
{not_great_eq} 	{
		yylval.tok = newtok();
		put_content_type(yylval.tok,yytext,"OPERATOR","LESS THAN EQUAL","enumerated" );
		return LESS_EQUAL;}

{left_brace} 		{
			yylval.tok = newtok();
			put_content_type(yylval.tok,yytext,"PUNCTUATION","LEFT_BRACE","enumerated" );
			return '{';}
{right_brace} 		{
			yylval.tok = newtok();
			put_content_type(yylval.tok,yytext,"PUNCTUATION","RIGHT_BRACE","enumerated" );
			return '}';}
{left_squar_bra} 	{
			yylval.tok = newtok();
			put_content_type(yylval.tok,yytext,"PUNCTUATION","RIGHT_SQUARE_BRACKER","enumerated" );
			return '[';}
{right_squar_bra} 	{
			yylval.tok = newtok(); 
			put_content_type(yylval.tok,yytext,"PUNCTUATION","LEFT_SQUARE_BRACKET","enumerated" );
			return ']';}
{left_pare} 		{
			yylval.tok = newtok();
			put_content_type(yylval.tok,yytext,"PUNCTUATION","LEFT_PARENTHESIS","enumerated" );
			return '(';}
{right_pare} 		{
			yylval.tok = newtok();
			put_content_type(yylval.tok,yytext,"PUNCTUATION","RIGHT_PARENTHESIS","enumerated" );
			return ')';}
{semicolon} 		{
			yylval.tok = newtok();
			put_content_type(yylval.tok,yytext,"PUNCTUATION","SEMICOLON","enumerated" );
			return ';';}
{comma} 		{
			yylval.tok = newtok();
			put_content_type(yylval.tok,yytext,"PUNCTUATION","COMMA","enumerated" );
			return ',';}
{colon} 		{
			yylval.tok = newtok();
			put_content_type(yylval.tok,yytext,"PUNCTUATION","COLON","enumerated" );
			return ':';}
{double_colon} 		{
			yylval.tok = newtok();
			put_content_type(yylval.tok,yytext,"PUNCTUATION","COLON COLON","enumerated" );
			return DOUBLE_COLON;}
{dot}	 		{
			yylval.tok = newtok();
			put_content_type(yylval.tok,yytext,"PUNCTUATION","DOT","enumerated" );
			return '.';}
{double_dot}	 	{
			yylval.tok = newtok();
			put_content_type(yylval.tok,yytext,"PUNCTUATION","DOT DOT","enumerated" );
			return DOTS;}

{illegal_id}		{fprintf(stderr,"Illegal Id \'%s\' in line %d \n",yytext,yylineno);
			/* dont return anything to parser*/;}
{id} 			{
			yylval.tok = newtok();
			put_content_type(yylval.tok,yytext,"IDENT",yytext,"char*" );
			return ID;}
{ignore_spaces}		{/*do nothing just skip*/}

.		 	{fprintf(stderr,"Undefined character \'%s\' in line %d \n",yytext,yylineno);
			/*return 8; do nothing just skip so we don't pass tokens to the parser.*/}
%%

void put_content_type(struct alpha_token_t* token,const char* content, const char* type,const char* specific_type, const char* extra){

	token->content = (char*)malloc((strlen(content)+1)*sizeof(char));
	strcpy(token->content,content);
	//printf("The token content is %s \n",token->content);

	/* allocate based on 'type', not 'content' (prevents buffer overflow) */
	token->type = (char*)malloc((strlen(type)+1)*sizeof(char));
	strcpy(token->type,type);
	//printf("The token type is %s \n",token->type);

	token->specific_type = (char*)malloc((strlen(specific_type)+1)*sizeof(char));
	strcpy(token->specific_type,specific_type);
	//printf("The token specific_type is %s \n",token->specific_type);

	token->extra = (char*)malloc((strlen(extra)+1)*sizeof(char));
	strcpy(token->extra,extra);
	//printf("The token extra is %s \n",token->extra);
}


void process_escape_characters(char* str) {
    if (!str) return;
    
    char* src = str;
    char* dst = str;
    int backslash = 0;
    
    while (*src) {
        if (!backslash && *src == '\\') {
            backslash = 1;
            src++;
            continue;
        }
        
        if (backslash) {
	    DEBUG_PRINT("Encountered escaped character \\%c at line %d\n",*src,yylineno);
            switch (*src) {
                case 'n':  *dst++ = '\n'; break;
                case 't':  *dst++ = '\t'; break;
                case '\\': *dst++ = '\\'; break;
                case '"':  *dst++ = '\"'; break;
                case '\'': *dst++ = '\''; break;
                case 'b':  *dst++ = '\b'; break;
                case 'r':  *dst++ = '\r'; break;
                case 'f':  *dst++ = '\f'; break;
                case 'a':  *dst++ = '\a'; break;
                case 'v':  *dst++ = '\v'; break;
                case '\n':
			*dst++ = '\\';
			*dst++ = '\n';
			break;
		case ' ': *dst++ = ' '; break;
                default:
                    // Keep both characters for invalid escapes
		    fprintf(stderr, "Warning: Invalid escape character \\%c at line %d\n",*src,yylineno);
                    *dst++ = '\\';
                    *dst++ = *src;
                    break;
            }
            backslash = 0;
            src++;
        } else {
            *dst++ = *src++;
        }

    }
    *dst = '\0';
}

int push_block_comment(int starting_line){

	DEBUG_PRINT("push block comment was called in line %d",yylineno);

	struct block_comment_node* new_node = (struct block_comment_node*)malloc(sizeof(struct block_comment_node));
	if(new_node == NULL){
		return 0;
	}

	new_node->starting_line = starting_line;
	new_node->next = Top;

	Top = new_node;
	return 1;
}

int pop_block_comment(void){

	DEBUG_PRINT("pop block comment was called in line %d",yylineno);
	
	if(Top == NULL){

		return -1;
	}

	struct block_comment_node* old_top = Top;
	Top = Top->next;

	int return_value = old_top->starting_line;
	free(old_top);
	return return_value;
}
