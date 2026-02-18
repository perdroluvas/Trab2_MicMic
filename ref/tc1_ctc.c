#include <avr/io.h>
#define F_CPU 8000000UL
int main(void)
{ DDRB = 0b00000110;//OC1A (PB1) e OC1B (PB2) como saida
PORTB = 0b00000000;//OC1A e OC1B = 0
TCCR1A = 0b01000000;//COM1A1:0 =01. COM1B1:0 = 00. WGM11:10 = 00
TCCR1B = 0b00001011;//WGM13:12 = 01. CS12:10 = 011 (prescaler = 64)
OCR1A = 7500;
//valor para comparacao
while (1);
//laco infinito
}