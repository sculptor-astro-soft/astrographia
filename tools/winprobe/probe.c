/* Compara la biblioteca matemática de esta compilación con la de glibc (tabla de referencia): error en ulp. */
#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "table.h"
static double d(uint64_t u){double x;memcpy(&x,&u,8);return x;}
static double ulp(double a,double b){ if(a==b) return 0; double m=fmax(fabs(a),fabs(b)); return fabs(a-b)/ (nextafter(m,INFINITY)-m); }
int main(void){
  double worst[20]={0}; int n=sizeof T/sizeof T[0];
  for(int i=0;i<n;i++){ int f=T[i].f; double x=d(T[i].x),y=d(T[i].y),r=d(T[i].r),c=0;
    switch(f){case 0:c=sin(x);break;case 1:c=cos(x);break;case 2:c=tan(x);break;case 3:c=asin(x);break;case 4:c=acos(x);break;
    case 5:c=atan(x);break;case 6:case 19:c=atan2(x,y);break;case 7:c=exp(x);break;case 8:c=log(x);break;case 9:c=pow(x,y);break;
    case 10:c=sqrt(x);break;case 11:c=cbrt(x);break;case 12:c=hypot(x,y);break;case 13:c=fmod(x,y);break;case 14:c=sinh(x);break;
    case 15:c=cosh(x);break;case 16:c=tanh(x);break;case 17:c=log10(x);break;case 18:c=floor(x);break;}
    double e=ulp(c,r); if(!(e<=worst[f])) worst[f]=e; }
  for(int f=0;f<20;f++) printf("%-7s peor error %.3g ulp%s\n",NM[f],worst[f],worst[f]>4?"   <<<":"");
  return 0;}
