/*
 * projeto_completo.c
 * Atividade 2 - Microprocessadores e Microcontroladores (UFPA)
 *
 * Projeto: Sistema de monitoramento de umidade com ATmega328P.
 * Objetivo: integrar ADC + LCD + TC1 (Normal/CTC/Captura) + WDT.
 *
 * Mapeamento de pinos (circuito no SimulIDE):
 *   PC0 (ADC0) -> potenciometro (entrada analogica)
 *   PC2        -> LCD RS
 *   PC3        -> LCD EN
 *   PD4..PD7   -> LCD D4..D7 (interface 4 bits)
 *   PB0 (ICP1) -> botao (captura + panico)
 *   PB1        -> buzzer
 *   PB2        -> LED verde (estado normal)
 *   PB3        -> LED vermelho (estado de alarme)
 *
 * Resumo de funcionamento:
 *   (1) Inicializacao e demonstracao do modo Captura (ICP1).
 *   (2) Operacao principal com amostragem periodica e exibicao no LCD.
 *   (3) Alarme por limiar de umidade e recuperacao por Watchdog.
 *
 * Referencias usadas no desenvolvimento:
 *   - O modo CTC foi tirado/adaptado de ref/tc1_ctc.c,
 *     arquivo de apoio baseado nos slides do professor Adalbery.
 *   - O modo Normal (overflow) foi tirado/adaptado de ref/tc1_normal.c,
 *     tambem baseado nos slides do professor Adalbery.
 *   - O modo Captura (ICP1) foi tirado/adaptado de ref/tc1_captura.c,
 *     tambem baseado nos slides do professor Adalbery.
 *   - Para registradores (ADC, Timer1 e WDT), consultamos o datasheet
 *     do ATmega328P.
 *   - Para inicializacao em 4 bits, consultamos a sequencia do HD44780.
 */

 #ifndef F_CPU
 #define F_CPU 16000000UL
 #endif
 
 #include <avr/io.h>
 #include <avr/interrupt.h>
 #include <util/delay.h>
 
 /* ======================== DEFINICOES ============================= */
 
 #define LCD_RS   PC2
 #define LCD_EN   PC3
 
 #define BUZZER   PB1
 #define LED_VRD  PB2     /* LED Verde */
 #define LED_VRM  PB3     /* LED Vermelho */
 #define BOTAO    PB0
 
 #define LIMIAR_UMIDADE 70
 
 /* =================== VARIAVEIS GLOBAIS =========================== */
 
 volatile uint8_t  flag_atualizar = 0;
 volatile uint16_t valor_adc = 0;
 volatile uint8_t  modo_tc1 = 0;       /* 0=CTC, 1=Normal, 2=Captura */
 volatile uint16_t captura_pulsos = 0;
 volatile uint8_t  captura_ok = 0;
 volatile uint16_t cnt_manual = 0;
 
 /* ================= LCD 16x2 (baseado em HD44780) ================= */
 
 /* Gera pulso de habilitacao no pino EN do LCD */
 static void lcd_pulse(void)
 {
     /* EN = PC3 = bit 3: mascara = 0b00001000, inverso = 0b11110111 */
     PORTC = PORTC | 0b00001000;    /* liga PC3 (EN = 1) */
     _delay_us(1);
     PORTC = PORTC & 0b11110111;    /* desliga PC3 (EN = 0) */
     _delay_us(100);
 }
 
 /* Envia nibble para o barramento de dados PD4..PD7 */
 static void lcd_nibble(uint8_t n)
 {
     uint8_t bits_baixos = PORTD & 0b00001111;  /* preserva PD3~PD0 */
     uint8_t bits_altos  = n     & 0b11110000;  /* pega os 4 bits do nibble */
     PORTD = bits_baixos | bits_altos;           /* junta e escreve no PORTD */
     lcd_pulse();
 }
 
 /* Envia 1 byte ao LCD em dois nibbles (4 bits) */
 /* rs=0 -> comando, rs=1 -> dado */
 static void lcd_byte(uint8_t b, uint8_t rs)
 {
     /* RS = PC2 = bit 2: mascara = 0b00000100, inverso = 0b11111011 */
     if (rs)
         PORTC = PORTC | 0b00000100;    /* RS = 1: modo dado */
     else
         PORTC = PORTC & 0b11111011;    /* RS = 0: modo comando */
 
     /* Envia nibble alto (bits 7-4), depois nibble baixo (bits 3-0 deslocados) */
     lcd_nibble(b);
     lcd_nibble(b << 4);
     _delay_us(50);
 }
 
 static void lcd_cmd(uint8_t c)
 {
     lcd_byte(c, 0);
     if (c <= 0x02) _delay_ms(2);  /* clear e home precisam de mais tempo */
 }
 
 static void lcd_char(char c)  { lcd_byte(c, 1); }
 
 static void lcd_str(const char *s)
 {
     while (*s) lcd_char(*s++);
 }
 
 /* Posiciona cursor: linha (0/1) e coluna (0..15) */
 static void lcd_pos(uint8_t lin, uint8_t col)
 {
     /* Comando Set DDRAM Address: 0b10000000 | endereco */
     /* Linha 0 = endereco 0x00, Linha 1 = endereco 0x40 */
     uint8_t endereco_linha;
     if (lin)
         endereco_linha = 0b01000000;  /* linha 1 */
     else
         endereco_linha = 0b00000000;  /* linha 0 */
 
     lcd_cmd(0b10000000 | endereco_linha | col);
 }
 
 /* Inicializacao padrao HD44780: 4 bits, 2 linhas, fonte 5x8 */
 static void lcd_init(void)
 {
     /* PC2 (RS) e PC3 (EN) como saida: seta bits 2 e 3 do DDRC */
     DDRC = DDRC | 0b00001100;
     /* PD4~PD7 como saida: seta bits 4-7 do DDRD */
     DDRD = DDRD | 0b11110000;
 
     _delay_ms(50);
 
     /* Sequencia de inicializacao (datasheet HD44780) */
     PORTC = PORTC & 0b11111011;     /* RS = 0: modo comando */
     lcd_nibble(0x30); _delay_ms(5);
     lcd_nibble(0x30); _delay_us(200);
     lcd_nibble(0x30); _delay_us(200);
     lcd_nibble(0x20); _delay_us(200);  /* muda para modo 4 bits */
 
     lcd_cmd(0x28);  /* 0b00101000: 4 bits, 2 linhas, fonte 5x8 */
     lcd_cmd(0x0C);  /* 0b00001100: display ON, cursor OFF */
     lcd_cmd(0x06);  /* 0b00000110: auto-incremento */
     lcd_cmd(0x01);  /* 0b00000001: limpa display */
 }
 
 /* Escreve inteiro sem sinal no LCD (sem sprintf para reduzir custo) */
 static void lcd_num(uint16_t n)
 {
     char buf[6];
     int i = 0;
     if (n == 0) { lcd_char('0'); return; }
     while (n > 0) { buf[i++] = '0' + (n % 10); n /= 10; }
     while (i > 0) lcd_char(buf[--i]);
 }
 
 /* ================= ADC (conforme datasheet ATmega328P) ========== */
 
 static void adc_init(void)
 {
     /* ADMUX: REFS1:0=01 (AVcc), MUX3:0=0000 (canal ADC0 = PC0) */
     ADMUX  = 0b01000000;
     /* ADCSRB: MUX5=0 e sem auto-trigger externo */
     ADCSRB = 0b00000000;
     /* ADCSRA: ADEN=1, ADPS2:0=111 (prescaler 128 -> clock ADC ~125 kHz) */
     ADCSRA = 0b10000111;
     /* DIDR0: desabilita entrada digital em ADC0 (PC0) para uso analogico */
     DIDR0  = 0b00000001;
 
     /* Conversao dummy para estabilizar referencia/holding capacitor */
     ADCSRA = ADCSRA | 0b01000000;
     while (ADCSRA & 0b01000000);
 }
 
 static uint16_t adc_read(void)
 {
     /* Forca leitura no canal ADC0 com referencia AVcc a cada amostra */
     ADMUX = (ADMUX & 0b11110000) | 0b00000000;
     /* ADSC = bit 6: liga para iniciar, hardware desliga quando termina */
     ADCSRA = ADCSRA | 0b01000000;    /* inicia conversao */
     while (ADCSRA & 0b01000000);     /* espera terminar */
     return ADC;
 }
 
 /* ============== TIMER1 (base: codigos da pasta ref/) ============ */
 
 /*
  * MODO CTC - Interrupcao a cada 1 segundo
  * Prescaler=256, F_timer=62500Hz, OCR1A=62499
  * ISR: TIMER1_COMPA_vect
  * Estrutura adaptada de ref/tc1_ctc.c (material de aula/slides)
  */
 static void tc1_modo_ctc(void)
 {
     /* TCCR1A: OC1A/OC1B desconectados, WGM11:10=00 */
     TCCR1A = 0b00000000;
     /* TCCR1B: WGM13:12=01 (CTC), CS12:10=100 (prescaler=256) */
     TCCR1B = 0b00001100;
     /* Timer conta de 0 ate 62499 (62500 ticks = 1 segundo) */
    /* Frequencia = 16MHz / 256 = 62500 Hz -> 62500 pulsos = 1s */
    OCR1A  = 62499;
     /* TIMSK1: OCIE1A=1 habilita interrupcao Compare Match A */
     TIMSK1 = 0b00000010;
     TCNT1  = 0;
     modo_tc1 = 0;
 }
 
 /*
  * MODO NORMAL - Buzzer de alarme (~500 Hz)
  * Prescaler=64, F_timer=250000Hz, preload=65286 -> overflow ~1ms
  * ISR: TIMER1_OVF_vect alterna PB1 (buzzer)
  * Estrutura adaptada de ref/tc1_normal.c (material de aula/slides)
  */
 static void tc1_modo_normal(void)
 {
     /* TCCR1A: OC1A/OC1B desconectados, WGM11:10=00 */
     TCCR1A = 0b00000000;
     /* TCCR1B: WGM13:12=00 (Normal), CS12:10=011 (prescaler=64) */
     TCCR1B = 0b00000011;
     /* TIMSK1: TOIE1=1 habilita interrupcao de overflow */
     TIMSK1 = 0b00000001;
     /* Preload: 65536 - 250 = 65286 -> overflow em 250 ticks = 1ms */
    /* Frequencia = 16MHz / 64 = 250 kHz -> 250 pulsos = 1ms */
    TCNT1  = 65286;
     cnt_manual = 0;
     modo_tc1 = 1;
 }
 
 /*
  * MODO CAPTURA - Mede duracao de pulso no pino ICP1 (PB0)
  * Prescaler=8, F_timer=2000000Hz, cada tick=0.5us
  * ISR: TIMER1_CAPT_vect
  * Estrutura adaptada de ref/tc1_captura.c (material de aula/slides)
  */
 static void tc1_modo_captura(void)
 {
     /* TCCR1A: OC1A/OC1B desconectados */
     TCCR1A = 0b00000000;
     /* TCCR1B: ICES1=0 (borda descida), CS12:10=101 (prescaler=1024) */
    /* Frequencia = 16MHz / 1024 = 15625 Hz. Resolucao = 64us. Estouro ~4.19s */
    TCCR1B = 0b00000101;
     /* TIMSK1: ICIE1=1 habilita interrupcao por captura */
     TIMSK1 = 0b00100000;
     TCNT1  = 0;
     captura_ok = 0;
     modo_tc1 = 2;
 }
 
 /* ============== WATCHDOG TIMER (conforme datasheet) ============== */
 
 /*
  * WDE=1 + WDIE=1, WDP3:0=0111 -> timeout ~2s
  * 1o estouro: ISR(WDT_vect)   2o estouro: reset
  */
 static void wdt_iniciar(void)
 {
     cli();
     __asm__ __volatile__("wdr");
     /* Desbloqueio de escrita: WDCE=1 e WDE=1 (janela de 4 ciclos) */
     WDTCSR = WDTCSR | 0b00011000;
     /* WDIE=1, WDE=1, WDP=0111 (~2s) */
     WDTCSR = 0b01001111;
     sei();
 }
 
 static void wdt_desabilitar(void)
 {
     cli();
     __asm__ __volatile__("wdr");
     /* Limpa WDRF (bit 3) do MCUSR: AND com 0b11110111 */
     MCUSR = MCUSR & 0b11110111;
     /* Desbloqueia e desabilita */
     WDTCSR = WDTCSR | 0b00011000;
     WDTCSR = 0b00000000;
     sei();
 }
 
 /* ============== ISRs ============================================= */
 
 /* CTC: disparada a cada 1 segundo, sinaliza leitura do ADC */
 ISR(TIMER1_COMPA_vect)
 {
     /* So sinaliza leitura. A conversao fica no loop principal. */
     /* Isso evita ISR longa e reduz risco de travamento no simulador. */
     flag_atualizar = 1;
 }
 
 /* Normal: disparada a cada ~1ms, alterna buzzer */
 ISR(TIMER1_OVF_vect)
 {
     TCNT1 = 65286;                     /* recarrega preload */
     /* XOR com 0b00000010 inverte somente PB1 (buzzer) */
     PORTB = PORTB ^ 0b00000010;
 }
 
 /* Captura: mede duracao do pulso no botao (ICP1) */
 ISR(TIMER1_CAPT_vect)
 {
     static uint8_t  estado = 0;
     static uint16_t t_inicio = 0;
 
     /* ICES1 = bit 6 do TCCR1B: 0=borda descida, 1=borda subida */
     if (estado == 0) {
         t_inicio = ICR1;
         /* Liga ICES1: OR com 0b01000000 ? proxima captura = borda subida */
         TCCR1B = TCCR1B | 0b01000000;
         estado = 1;
     } else {
         captura_pulsos = ICR1 - t_inicio;
         captura_ok = 1;
         /* Desliga ICES1: AND com 0b10111111 ? proxima captura = borda descida */
         TCCR1B = TCCR1B & 0b10111111;
         estado = 0;
     }
 }
 
 /* WDT: executada quando o sistema trava (wdr parou de ser chamado) */
 ISR(WDT_vect)
 {
     lcd_cmd(0x01);
     lcd_pos(0, 0);
     lcd_str("ERRO! WDT RESET");
     lcd_pos(1, 0);
     lcd_str("Reiniciando...");
     _delay_ms(500);
 }
 
 /* ======================== MAIN =================================== */
 
 int main(void)
 {
     uint8_t causa_reset = MCUSR;
     uint8_t fallback_poll = 0;
     MCUSR = 0;
     wdt_desabilitar();
 
     /*
      * Configuracao inicial da porta B:
      *   PB0 entrada com pull-up (botao)
      *   PB1/PB2/PB3 saida (buzzer e LEDs)
      */
     DDRB  = 0b00001110;
     PORTB = 0b00000001;
 
     lcd_init();
     adc_init();
 
     /* Se ultimo reset foi pelo WDT (WDRF = bit 3) */
     if (causa_reset & 0b00001000) {
         lcd_pos(0, 0); lcd_str("Reset por WDT!");
         lcd_pos(1, 0); lcd_str("Reiniciado OK");
         _delay_ms(2000);
         lcd_cmd(0x01);
     }
 
     lcd_pos(0, 0); lcd_str("Sist. Umidade");
     lcd_pos(1, 0); lcd_str("Iniciando...");
     _delay_ms(1500);
 
     /* Etapa 1: demonstracao de captura em ICP1 (base ref/tc1_captura.c) */
     lcd_cmd(0x01);
     lcd_pos(0, 0); lcd_str("Modo Captura");
     lcd_pos(1, 0); lcd_str("Pressione btn");
 
     tc1_modo_captura();
     sei();
 
     for (uint16_t t = 0; t < 10000 && !captura_ok; t++)
         _delay_ms(1);
 
     cli();
     lcd_cmd(0x01);
 
     if (captura_ok) {
        /* Calculo: (pulsos * 64us) / 1000 = tempo em ms */
        uint16_t duracao_ms = (uint16_t)((uint32_t)captura_pulsos * 64UL / 1000UL);
         lcd_pos(0, 0); lcd_str("Pulso:");  lcd_num(captura_pulsos);
         lcd_pos(1, 0); lcd_str("Duracao:"); lcd_num(duracao_ms); lcd_str("ms");
     } else {
         lcd_pos(0, 0); lcd_str("Captura: sem");
         lcd_pos(1, 0); lcd_str("sinal (timeout)");
     }
     _delay_ms(7000);
 
     /* Etapa 2: operacao principal (CTC + WDT) */
     tc1_modo_ctc();
     wdt_iniciar();
     sei();  /* reabilita interrupcoes para o Compare Match do Timer1 */
 
     lcd_cmd(0x01);
     lcd_pos(0, 0);
     lcd_str("Umidade:");
 
     while (1) {
         __asm__ __volatile__("wdr");   /* alimenta o watchdog */
 
         /* Botao de panico: PB0 em nivel baixo (ativo em 0) */
         if (!(PINB & 0b00000001)) {
             _delay_ms(50);  /* debounce */
             if (!(PINB & 0b00000001)) {
                 lcd_cmd(0x01);
                 lcd_pos(0, 0); lcd_str("!! PANICO !!");
                 lcd_pos(1, 0); lcd_str("Sist. travou!");
                 while (1);  /* loop infinito -> WDT provoca reset */
             }
         }
 
         if (flag_atualizar) {
             flag_atualizar = 0;
             valor_adc = adc_read();  /* leitura ADC no contexto principal */
             uint8_t umidade = (uint8_t)((valor_adc * 100UL) / 1023);
 
             lcd_pos(0, 9);
             if (umidade < 10)  lcd_char(' ');
             if (umidade < 100) lcd_char(' ');
             lcd_num(umidade);
             lcd_char('%');
 
 
             if (umidade > LIMIAR_UMIDADE) {
                 /* Estado ALARME: vermelho ligado, verde desligado */
                 PORTB = PORTB | 0b00001000;    /* liga PB3 (LED vermelho) */
                 PORTB = PORTB & 0b11111011;    /* desliga PB2 (LED verde) */
 
                 lcd_pos(1, 0); lcd_str("ALARME! Alta  ");
 
                 if (modo_tc1 != 1) {
                     cli(); tc1_modo_normal(); sei();
                 }
             } else {
                 /* Estado NORMAL: verde ligado, vermelho e buzzer desligados */
                 PORTB = PORTB | 0b00000100;    /* liga PB2 (LED verde) */
                 PORTB = PORTB & 0b11110111;    /* desliga PB3 (LED vermelho) */
                 PORTB = PORTB & 0b11111101;    /* desliga PB1 (buzzer) */
 
                 lcd_pos(1, 0); lcd_str("Normal        ");
 
                 if (modo_tc1 != 0) {
                     cli(); tc1_modo_ctc(); sei();
                 }
             }
         }
 
         /*
          * Fallback para simulacao: caso a ISR de CTC nao dispare,
          * forca uma atualizacao periodica para manter a leitura fluida.
          */
         if ((modo_tc1 == 0) && (flag_atualizar == 0)) {
             _delay_ms(10);
             if (++fallback_poll >= 10) {   /* ~100 ms */
                 fallback_poll = 0;
                 flag_atualizar = 1;
             }
         } else {
             fallback_poll = 0;
         }
 
         /* Em modo Normal, faz leitura manual do ADC a cada ~1 s */
         if (modo_tc1 == 1) {
             _delay_ms(1);
             if (++cnt_manual >= 1000) {
                 cnt_manual = 0;
                 valor_adc = adc_read();
                 flag_atualizar = 1;
             }
         }
     }
 
     return 0;
 }
 