#ifndef LAZY_H
#define LAZY_H

unsigned lazy_mask(unsigned a, unsigned b, unsigned c);
int lazy_any(int a, int b, int c);
int lazy_below(unsigned char x);
unsigned long lazy_sum(unsigned long n);
void lazy_bump(void);
void lazy_twice(void);
unsigned long lazy_counted(void);

#endif
