#include "util.h"
#include "hash.h"
#include <stdio.h>
#include <string>
using namespace util;
int fails=0;
void re(const char*p,int f,const char*s,bool exp,int so=-1,int eo=-1,int g1s=-2,int g1e=-2){
  Regex r; std::string e; if(!r.compile(p,f,&e)){ if(exp){printf("FAIL compile %s: %s\n",p,e.c_str());fails++;} return;}
  Match m; bool got=r.search(s,&m);
  bool ok = got==exp && (!got || so<0 || (m.so[0]==so && m.eo[0]==eo)) && (g1s==-2 || (m.so[1]==g1s&&m.eo[1]==g1e));
  if(!ok){printf("FAIL /%s/ on '%s': got %d [%d,%d] g1[%d,%d]\n",p,s,got,m.so[0],m.eo[0],m.so[1],m.eo[1]);fails++;}
}
int main(){
  re("abc",0,"xxabcxx",true,2,5);
  re("a.c",0,"abc",true,0,3);
  re("^abc",0,"xabc",false);
  re("abc$",0,"xabc",true,1,4);
  re("a*",0,"bbb",true,0,0);
  re("ba*",0,"baaab",true,0,4);
  re("\\(ab\\)*c",0,"ababc",true,0,5,2,4);
  re("(ab)+c",RE_EXTENDED,"xababc",true,1,6,3,5);
  re("a{2,3}",RE_EXTENDED,"aaaa",true,0,3);
  re("a\\{2\\}",0,"aaaa",true,0,2);
  re("colou?r",RE_EXTENDED,"color",true,0,5);
  re("cat|dog",RE_EXTENDED,"hotdog",true,3,6);
  re("cat\\|dog",0,"hotdog",true,3,6);
  re("[0-9]+",RE_EXTENDED,"abc123def",true,3,6);
  re("[[:alpha:]]+",RE_EXTENDED,"12ab3",true,2,4);
  re("[^a-z]",0,"abcD",true,3,4);
  re("\\bfoo\\b",0,"a foo b",true,2,5);
  re("\\bfoo\\b",0,"afoob",false);
  re("\\(a\\)\\1",0,"xaa",true,1,3);
  re("HELLO",RE_ICASE,"say hello",true,4,9);
  re("(a*)*b",RE_EXTENDED,"aaab",true,0,4);
  re("(a|b)*c",RE_EXTENDED,"abababc",true,0,7);
  re("x+",RE_EXTENDED,"",false);
  re("^$",0,"",true,0,0);
  re("a+b",0,"a+b",true,0,3);   // BRE + literal
  re("\\w+@\\w+\\.com",RE_EXTENDED,"mail bob@site.com now",true,5,17);
  re("[]a]",0,"]",true,0,1);
  re("^(([0-9]{1,3})\\.){3}[0-9]{1,3}$",RE_EXTENDED,"192.168.1.10",true);
  re("*a",0,"*a",true,0,2);
  // fnmatch
  struct {const char*p,*s;bool e;int f;} fm[]={{"*.txt","a.txt",1,0},{"*.txt","a.txt.bak",0,0},{"a?c","abc",1,0},{"[a-c]x","bx",1,0},
   {"[!a-c]x","bx",0,0},{"*","a/b",1,0},{"*","a/b",0,FNM_PATHNAME_},{"*","",1,0},{"\\*","*",1,0},{"*",".hidden",0,FNM_PERIOD_},{"[[:digit:]]*","5ab",1,0}};
  for(auto&t:fm) if(fnmatch(t.p,t.s,t.f)!=t.e){printf("FAIL fnmatch %s %s\n",t.p,t.s);fails++;}
  // crypt
  printf("%s\n", hash::crypt_sha512("password","$6$saltsalt").c_str());
  printf("%s\n", hash::crypt_sha512("Hello world!","$6$rounds=10000$saltstringsaltstring").c_str());
  printf("%s\n", hash::crypt_sha256("password","$5$saltsalt").c_str());
  printf("%s\n", hash::hex(hash::raw(hash::SHA256,"abc")).c_str());
  printf("%s\n", hash::hex(hash::raw(hash::MD5,"abc")).c_str());
  printf("fails=%d\n",fails);
}
