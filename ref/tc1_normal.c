#include <avr/io.h>
#include <avr/interrupt.h>
#define F_CPU 8000000UL
int main(void)
{ DDRB = 0b00100000;//pino do PB5 como saida
PORTB = 0b00000000;//PB5 = 0, apaga led
TCCR1A = 0b00000000;//COM1A(1:0) e COM1B(1:0) = 00. WGM1(1:0) = 00
TCCR1B = 0b00000011;//WGM1(3:2) = 00. CS1(2:0) = 011 (prescaler = 64)
TIMSK1 = 1<<TOIE1; //habilita interrupcao do TC1
sei();//habilita interrupcao geral
while (1);//laco infinito
}

//tratamento da interrupcao do estouro de TC1
ISR(TIMER1_OVF_vect)
//F_CPU em 8 MHZ, estouro em 524 ms
{ 
    PORTB ^= 0b00100000; //inverte estado PB5
}