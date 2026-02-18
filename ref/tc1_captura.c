#define F_CPU 8000000UL
#include <avr/io.h>
#include <avr/interrupt.h>
#include <stdio.h>
ISR(TIMER1_CAPT_vect); //prototipo da funcao
void uartInit (void); //prototipo da funcao
static int put_char (char c,FILE *stream); //prototipo da funcao
static FILE mystdout = FDEV_SETUP_STREAM(put_char,NULL,_FDEV_SETUP_WRITE);
void uartInit (void)
//inicializa uart
{ UBRR0 = F_CPU/16/38400-1;
//ajusta a taxa de transmissao
UCSR0A = 0;
//valor padrao
UCSR0B = (1<<RXEN0) |(1<<TXEN0); //habilita a transmissao e recepcao
UCSR0C = (1<<UCSZ01)|(1<<UCSZ00);//assincrono, 8 bits, 1 bit de parada, sem paridade
}
static int put_char (char c,FILE *stream) //direciona string para UART
{ while(!(UCSR0A & (1<<UDRE0)));
//aguarda ultimo dado ser enviado
UDR0 = c;
//envia caracter
return 0;
}
ISR(TIMER1_CAPT_vect) //interrupcao na borda de ICP1
{ static uint8_t estado = 0;
static uint16_t inicio, fim;
uint16_t npulsos;
float periodo;
if (estado == 0)
{ inicio = ICR1; //primeira captura de TCNT1
estado = 1;
//aguarda segunda captura de TCNT1
}
else
{ fim = ICR1;
//segunda captura de TCNT1
npulsos = fim-inicio; //calcula o numero de pulsos
periodo = (npulsos*8.0)/8000000.0;
printf("%u - %5.3f s - %6.3f Hz\n",npulsos,periodo,(1/periodo));//valores calculados
estado = 0;
//Aguarda primeira captura de TCNT1
}
}

int main()
{ uartInit();
//inicializa uart com interrupcao ativa
stdout = &mystdout; //direciona uart como saida padrao
TCCR1A = 0b00000000; //pinos OC1A(PB1) e OC1B(PB2) desconectados do contador
TCCR1B = 0b01000010; //prescaler = 8, captura na borda de subida
TIMSK1 |= 1<<ICIE1; //habilita a interrupcao por captura
sei();
//habilita interrupcoes globais
while(1);
//laco infinito
}