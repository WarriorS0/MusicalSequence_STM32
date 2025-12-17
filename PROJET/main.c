#include "sys/clock.h"
#include <libopencm3/cm3/scb.h>
#include <libopencm3/cm3/systick.h>
#include <libopencm3/stm32/adc.h>
#include <libopencm3/stm32/exti.h>
#include <libopencm3/stm32/gpio.h>
#include <libopencm3/stm32/rcc.h>
#include <libopencm3/stm32/syscfg.h>
#include <libopencm3/stm32/usart.h>
#include <libopencmsis/core_cm3.h>
#include <libopencm3/stm32/timer.h>
#include <stdio.h>
#include <string.h>

#ifndef USE_RAW_REGISTER
#define USE_RAW_REGISTER 1
#endif

#define MAX_BUFFER 300 // MAX LENGTH OF CHAR BUFFER (USART)
#define MAX_SEQ 100 // MAX LENGTH OF NOTE SEQUENCE

uint32_t cpt_systick = 0;
uint32_t char_keyboard;
uint32_t seed = 0;

// FREQUENCES NOTES
static const uint32_t LA = 440U;
static const uint32_t LAd = 466U;
static const uint32_t SI = 494U;
static const uint32_t DO = 523U;
static const uint32_t DOd = 554U;
static const uint32_t RE = 587U;
static const uint32_t REd = 622U;
static const uint32_t MI = 659U;
static const uint32_t FA = 698U;
static const uint32_t FAd = 740U;
static const uint32_t SOL = 784U;
static const uint32_t SOLd = 830U;
static const uint32_t NOT = 0U;


// STRUCT NOTE
struct note {
    uint32_t freq;
    uint32_t duration;
};

// PWM CLOCK VAR
volatile uint32_t ARR = 999;
volatile uint32_t PSC = 100;

// VAR SEQUENCE
volatile uint32_t SEQ_LENGTH = 3;
volatile struct note SEQ[MAX_SEQ] = {{LA, 1}, {SI, 1},{DO, 1}};
volatile uint32_t DURATIONS[MAX_SEQ];
volatile uint32_t SEQ_DURATION = 0;
volatile uint32_t INDEX_SEQ = 0;

// volatile uint32_t last_note_index = 0;

volatile char RX_BUFFER[MAX_BUFFER];
volatile uint32_t INDEX_RX = 0;
volatile uint8_t END_SEQ = 0;

volatile struct note NEXT_SEQ[MAX_SEQ];
volatile uint32_t LENGTH_NEXT = 0;

void init_LD2(void) {
#if USE_RAW_REGISTER
    /* on positionne ce qu'il faut dans les différents
       registres concernés */
    RCC_AHB1ENR |= 0x01;
    GPIOA_MODER = (GPIOA_MODER & 0xFFFFF3FF) | 0x00000400;
    GPIOA_OTYPER &= ~(0x1 << 5);
    GPIOA_OSPEEDR |= 0x03 << 10;
    GPIOA_PUPDR &= 0xFFFFF3FF;
#else
    rcc_periph_clock_enable(RCC_GPIOA);
    gpio_mode_setup(GPIOA, GPIO_MODE_OUTPUT, GPIO_PUPD_NONE, GPIO5);
#endif
}

void reset_rx_buffer(void) {
    for(int i=0; i<MAX_BUFFER; i++){
        RX_BUFFER[i] = 0;
    }
}

void init_BP(void) {
    RCC_AHB1ENR |= 0x04;
    GPIOA_MODER &= 0xF3FFFFFF;
    GPIOA_PUPDR = (GPIOA_PUPDR & 0xF7FFFFFF) | 0x08000000;
}

void init_PWM(void){ // Channel 4 / TIMER PWM for buzzer
    
    rcc_periph_clock_enable(RCC_TIM4);

    timer_set_prescaler(TIM4, 200);
    ARR = get_APB1CLK() /((PSC+1) * SEQ[0].freq) - 1;
    timer_set_period(TIM4, ARR);

    timer_set_oc_mode(TIM4, TIM_OC4, TIM_OCM_PWM1);
    timer_enable_preload(TIM4);
    timer_enable_oc_preload(TIM4, TIM_OC4);
    timer_set_oc_value(TIM4, TIM_OC4, 10);

    timer_generate_event(TIM4, TIM_EGR_UG);

    timer_enable_counter(TIM4);
    timer_enable_oc_output(TIM4, TIM_OC4);
}

void init_buzzer(void){ // PB9

    rcc_periph_clock_enable(RCC_GPIOB);
    gpio_mode_setup(GPIOB, GPIO_MODE_AF, GPIO_PUPD_NONE, GPIO9);
    gpio_set_af(GPIOB, GPIO_AF2, GPIO9);


    init_PWM();
}

/* Ne pas optimiser cette fonction : on dépend du nombre
 * approximatif d'instructions qu'elle exécute
 */
__attribute__((optimize("O0"))) void tempo_500ms(void) {
    volatile uint32_t duree;
    /* estimation, suppose que le compilateur n'optimise pas trop... */
    for (duree = 0; duree < 5600000; duree++) {
        ;
    }
}

/* fonction agissant comme une barrière pour les accès mémoires */
inline static void barriere(void) { __asm__ volatile("" ::: "memory"); }


void change_seq(void){
    systick_counter_disable();
    SEQ_DURATION = 0;
    for(uint32_t i=0; i<LENGTH_NEXT; i++){
        SEQ[i] = NEXT_SEQ[i];
    }
    SEQ_LENGTH = LENGTH_NEXT;
    for(uint32_t i=0; i<SEQ_LENGTH; i++) {
        SEQ_DURATION += SEQ[i].duration*500; // SEQ_DURATION in ms
        DURATIONS[i] = SEQ_DURATION;
    }
    systick_set_frequency(SEQ_DURATION, get_SYSCLK());
    systick_counter_enable();
}

void buttonIRQ_PB8_init(void) {

    rcc_periph_clock_enable(RCC_GPIOB);
    rcc_periph_clock_enable(RCC_SYSCFG);

    gpio_mode_setup(GPIOB, GPIO_MODE_INPUT, GPIO_PUPD_PULLUP, GPIO8);
    exti_select_source(EXTI8, GPIOB);
    exti_enable_request(EXTI8);
    exti_set_trigger(EXTI8, EXTI_TRIGGER_FALLING);
    exti_reset_request(EXTI8);
    nvic_enable_irq(NVIC_EXTI9_5_IRQ);
}

void exti9_5_isr(void) {
    if(exti_get_flag_status(EXTI8)){
        exti_reset_request(EXTI8);

        gpio_set(GPIOA, GPIO5);
        change_seq();
    }
}

void init_USART(void) {

    rcc_periph_clock_enable(RCC_GPIOA);
    rcc_periph_clock_enable(RCC_USART2);
    gpio_mode_setup(GPIOA, GPIO_MODE_AF, GPIO_PUPD_NONE, GPIO2 | GPIO3);
    gpio_set_af(GPIOA, GPIO_AF7, GPIO2 | GPIO3);

    usart_set_baudrate(USART2, 9600);
    usart_set_databits(USART2, 8);
    usart_set_stopbits(USART2, USART_STOPBITS_1);
    usart_set_mode(USART2, USART_MODE_TX_RX);
    usart_set_parity(USART2, USART_PARITY_NONE);
    usart_set_flow_control(USART2, USART_FLOWCONTROL_NONE);

    usart_enable_rx_interrupt(USART2);

    usart_enable(USART2);
    nvic_enable_irq(NVIC_USART2_IRQ);
}

volatile uint8_t rx_char;

void usart2_isr(void)
{
    if (usart_get_flag(USART2, USART_SR_RXNE)) {
        rx_char = usart_recv(USART2);   /* Lecture efface RXNE */

        if(seed == 0){
            seed = cpt_systick;
        }

        if (rx_char == '\r' || rx_char == '\n'){
            RX_BUFFER[INDEX_RX] = '\0';
            END_SEQ = 1;
            INDEX_RX = 0;
            usart_send_blocking(USART2, '\r');
            usart_send_blocking(USART2, '\n');
        } else {
            usart_send_blocking(USART2, rx_char); /* echo */
            RX_BUFFER[INDEX_RX] = rx_char;
            INDEX_RX++;
        }
    }
}

/* Initialisation du timer système (systick) */
/* La fréquence en entrée est en Hz.
 * Elle doit être >= 11Hz du fait de la taille du registre LOAD */
void systick_init(uint32_t freq) {
#if USE_RAW_REGISTER
    /* ATTENTION: la valeur calculée doit tenir dans le registre sur 24 bits */
    uint32_t p = get_SYSCLK() / freq;
    STK_RVR = (p - 1) & 0x00FFFFFF;
    STK_CVR = 0;
    STK_CSR |= STK_CSR_CLKSOURCE | STK_CSR_TICKINT | STK_CSR_ENABLE;
#else
    /* De manière équivalente, mais en passant par l'API

       Note: l'API gère la configuration où la fréquence de l'horloge
       source divisé par 8, on peut alors descendre jusqu'à une
       fréquence de 2Hz (au lieu de 11Hz).
     */
    systick_set_frequency(freq, get_SYSCLK());
    systick_counter_enable();
    /* activation des interruptions en dernier */
    systick_interrupt_enable();
#endif
}

void change_frequency(uint16_t frequency){
    ARR = get_APB1CLK() /((PSC+1) * frequency) - 1;
    //printf("%ld\r\n", ARR);
    //printf("%ld\r\n", get_ftimer());
    timer_disable_counter(TIM4);
    timer_set_period(TIM4, ARR);
    timer_enable_counter(TIM4);
}

void configuration_potentiometre(void) {
    RCC_AHB1ENR |= (1 << 1);
    RCC_APB2ENR |= (1 << 8);
    GPIOB_MODER |= (3 << 0);

    ADC1_CR2 |= (1 << 0);
    ADC1_CR1 &= ~(3 << 24);
    ADC1_SMPR2 |= (7 << 24);
    ADC1_SQR1 = 0;
    ADC2_SQR2 = 0;
    ADC1_SQR3 = (8 << 0);
}

uint32_t mesure_potentiometre(void) {
    ADC1_CR2 |= (1 << 30);
    while (!(ADC1_SR & (1 << 1)))
        ;
    return ADC1_DR;
}

void sys_tick_handler() {

    if(cpt_systick % SEQ_DURATION >= DURATIONS[INDEX_SEQ]-1){
        INDEX_SEQ++;
        if (INDEX_SEQ == SEQ_LENGTH)
            INDEX_SEQ = 0;
        change_frequency(SEQ[INDEX_SEQ].freq);
    } 
    
    cpt_systick++;
}

void _putc(const char c) {
    while ((USART2_SR & 0x80) == 0)
        ;
    USART2_DR = c;
}

void _puts(const char *c) {
    int len = strlen(c);
    for (int i = 0; i < len; i++) {
        _putc(c[i]);
    }
}

char _getc(void) {
    char c;
    printf("car : ");
    scanf("%c\r\n", &c);
    return c;
}

static volatile uint32_t mode = 0;

double power(double x, double p){
    double k=1;
    if (p >= 0) {
        for(double i=0; i<p; i++){
            k*=x;
        }
        return k;
    }
    for(int j=0;j<=-p;j++){
        x=x/2;
    }
    return x;
}

uint32_t random_freq(void){
    seed = seed * 12387363 + 19289374;
    return seed % (3000-300+1) + 300;
}

void convert_buffer(void) { // convert char buffer array into (struct note) array
    uint32_t i_char = 0;
    uint32_t k = 0;
    uint8_t default_f = 0; 
    uint8_t octave = 3;

    struct note new;

    while(RX_BUFFER[i_char] != '\0'){
        switch(RX_BUFFER[i_char]) {
            case 'A':
                switch(RX_BUFFER[i_char+1]){
                    case '#':
                        if(RX_BUFFER[i_char+2] == ':') {
                            new.freq = LAd * (power(2,((int32_t) octave)-3));
                            new.duration =  RX_BUFFER[i_char+3] - '0';
                            NEXT_SEQ[k] = new;
                            i_char+=4;
                        } else {
                            new.freq = LAd * (power(2,((int32_t) octave) -3));
                            new.duration =  1;
                            NEXT_SEQ[k] = new;
                            i_char += 2;
                        }
                    break;
                    case ':':
                        new.freq =  LA * (power(2,((int32_t) octave) -3));
                        new.duration =  RX_BUFFER[i_char+2] - '0';
                        NEXT_SEQ[k] = new;
                        i_char+=3;
                    break;
                    default:
                        new.freq =  LA * (power(2,((int32_t) octave) -3));
                        new.duration = 1;
                        NEXT_SEQ[k] = new;
                        i_char++;
                    break;
                }
            break;
            case 'B':
                switch(RX_BUFFER[i_char+1]){
                    case '#':
                        if(RX_BUFFER[i_char+2] == ':') {
                            new.freq =  DO * (power(2,((int32_t) octave) -3));
                            new.duration = RX_BUFFER[i_char+3] - '0'; 
                            NEXT_SEQ[k] = new;
                            i_char+=4;
                        } else {
                            new.freq =  DO * (power(2,((int32_t) octave) -3));
                            new.duration = 1; 
                            NEXT_SEQ[k] = new;
                            i_char += 2;
                        }
                    break;
                    case ':':
                        new.freq =  SI * (power(2,((int32_t) octave) -3));
                        new.duration = RX_BUFFER[i_char+2] - '0'; 
                        NEXT_SEQ[k] = new;
                        i_char+=3;
                    break;
                    default:
                        new.freq =  SI * (power(2,((int32_t) octave) -3));
                        new.duration = 1; 
                        NEXT_SEQ[k] = new;
                        i_char++;
                    break;
                }
            break;
            case 'C':
                switch(RX_BUFFER[i_char+1]){
                    case '#':
                        if(RX_BUFFER[i_char+2] == ':') {
                            new.freq =  DOd * (power(2,((int32_t) octave) -3));
                            new.duration = RX_BUFFER[i_char+3] - '0'; 
                            NEXT_SEQ[k] = new;
                            i_char+=4;
                        } else {
                            new.freq =  DOd * (power(2,((int32_t) octave) -3));
                            new.duration = 1; 
                            NEXT_SEQ[k] = new;
                            i_char += 2;
                        }
                    break;
                    case ':':
                        new.freq =  DO * (power(2,((int32_t) octave) -3));
                        new.duration = RX_BUFFER[i_char+2] - '0'; 
                        NEXT_SEQ[k] = new;
                        i_char+=3;
                    break;
                    default:
                        new.freq =  DO * (power(2,((int32_t) octave) -3));
                        new.duration = 1; 
                        NEXT_SEQ[k] = new;
                        i_char++;
                    break;
                }
            break;
            case 'D':
                switch(RX_BUFFER[i_char+1]){
                    case '#':
                        if(RX_BUFFER[i_char+2] == ':') {
                            new.freq =  REd * (power(2,((int32_t) octave) -3));
                            new.duration = RX_BUFFER[i_char+3] - '0'; 
                            NEXT_SEQ[k] = new;
                            i_char+=4;
                        } else {
                            new.freq =  REd * (power(2,((int32_t) octave) -3));
                            new.duration = 1; 
                            NEXT_SEQ[k] = new;
                            i_char += 2;
                        }
                    break;
                    case ':':
                        new.freq =  RE * (power(2,((int32_t) octave) -3));
                        new.duration = RX_BUFFER[i_char+2] - '0'; 
                        NEXT_SEQ[k] = new;
                        i_char+=3;
                    break;
                    default:
                        new.freq =  RE * (power(2,((int32_t) octave) -3));
                        new.duration = 1; 
                        NEXT_SEQ[k] = new;
                        i_char++;
                    break;
                }
            break;
            case 'E':
                switch(RX_BUFFER[i_char+1]){
                    case '#':
                        if(RX_BUFFER[i_char+2] == ':') {
                            new.freq =  FA * (power(2,((int32_t) octave) -3));
                            new.duration = RX_BUFFER[i_char+3] - '0'; 
                            NEXT_SEQ[k] = new;
                            i_char+=4;
                        } else {
                            new.freq =  FA * (power(2,((int32_t) octave) -3));
                            new.duration = 1; 
                            NEXT_SEQ[k] = new;
                            i_char += 2;
                        }
                    break;
                    case ':':
                        new.freq =  MI * (power(2,((int32_t) octave) -3));
                        new.duration = RX_BUFFER[i_char+2] - '0'; 
                        NEXT_SEQ[k] = new;
                        i_char+=3;
                    break;
                    default:
                        new.freq =  MI * (power(2,((int32_t) octave) -3));
                        new.duration = 1; 
                        NEXT_SEQ[k] = new;
                        i_char++;
                    break;
                }
            break;
            case 'F':
                switch(RX_BUFFER[i_char+1]){
                    case '#':
                        if(RX_BUFFER[i_char+2] == ':') {
                            new.freq =  FAd * (power(2,((int32_t) octave) -3));
                            new.duration = RX_BUFFER[i_char+3] - '0'; 
                            NEXT_SEQ[k] = new;
                            i_char+=4;
                        } else {
                            new.freq =  FAd * (power(2,((int32_t) octave) -3));
                            new.duration = 1; 
                            NEXT_SEQ[k] = new;
                            i_char += 2;
                        }
                    break;
                    case ':':
                        new.freq =  FA * (power(2,((int32_t) octave) -3));
                        new.duration = RX_BUFFER[i_char+2] - '0'; 
                        NEXT_SEQ[k] = new;
                        i_char+=3;
                    break;
                    default:
                        new.freq =  FA * (power(2,((int32_t) octave) -3));
                        new.duration = 1; 
                        NEXT_SEQ[k] = new;
                        i_char++;
                    break;
                }
            break;
            case 'G':
                switch(RX_BUFFER[i_char+1]){
                    case '#':
                        if(RX_BUFFER[i_char+2] == ':') {
                            new.freq =  SOLd * (power(2,((int32_t) octave) -3));
                            new.duration = RX_BUFFER[i_char+3] - '0'; 
                            NEXT_SEQ[k] = new;
                            i_char+=4;
                        } else {
                            new.freq =  SOLd * (power(2,((int32_t) octave) -3));
                            new.duration = 1; 
                            NEXT_SEQ[k] = new;
                            i_char += 2;
                        }
                    break;
                    case ':':
                        new.freq =  SOL * (power(2,((int32_t) octave) -3));
                        new.duration = RX_BUFFER[i_char+2] - '0'; 
                        NEXT_SEQ[k] = new;
                        i_char+=3;
                    break;
                    default:
                        new.freq =  SOL * (power(2,((int32_t) octave) -3));
                        new.duration = 1; 
                        NEXT_SEQ[k] = new;
                        i_char++;
                    break;
                }
            break;
            case 'N':
                switch(RX_BUFFER[i_char+1]){
                    case '#':
                        if(RX_BUFFER[i_char+2] == ':') {
                            new.freq = NOT;
                            new.duration = RX_BUFFER[i_char+3] - '0'; 
                            NEXT_SEQ[k] = new;
                            i_char+=4;
                        } else {
                            new.freq = NOT;
                            new.duration = 1; 
                            NEXT_SEQ[k] = new;
                            i_char += 2;
                        }
                    break;
                    case ':':
                        new.freq = NOT;
                        new.duration = RX_BUFFER[i_char+2] - '0'; 
                        NEXT_SEQ[k] = new;
                        i_char+=3;
                    break;
                    default:
                        new.freq = NOT;
                        new.duration = 1; 
                        NEXT_SEQ[k] = new;
                        i_char++;
                    break;
                }
            break;
            case '?':
                uint32_t rand_freq = random_freq();
                switch(RX_BUFFER[i_char+1]){
                    case ':':
                        new.freq = rand_freq;
                        new.duration = RX_BUFFER[i_char+2] - '0'; 
                        NEXT_SEQ[k] = new;
                        i_char+=3;
                    break;
                    default:
                        new.freq = rand_freq;
                        new.duration = 1; 
                        NEXT_SEQ[k] = new;
                        i_char++;
                    break;
                }
            break;
            // Octave
            case '0':
            case '1':
            case '2':
            case '3':
            case '4':
            case '5':
            case '6':
            case '7':
            case '8':
            case '9':
                octave = (uint8_t) (RX_BUFFER[i_char]-'0');
                default_f = 1;
                break;
            default:
                default_f = 1;
            break;
        }
        i_char++;
        if (!default_f)
            k++;
        default_f = 0;
    }
    LENGTH_NEXT = k;
}

int main(void) {
    printf("\e[2J\e[1;1H\r\n");
    // printf("\e[01;32m*** Welcome to Nucleo F446 ! ***\e[00m\r\n");

    // printf("\e[01;31m\t%08lx-%08lx-%08lx\e[00m\r\n", DESIG_UNIQUE_ID0,
    //        DESIG_UNIQUE_ID1, DESIG_UNIQUE_ID2);
    // printf("SYSCLK = %9lu Hz\r\n", get_SYSCLK());
    // printf("AHBCLK = %9lu Hz\r\n", get_AHBCLK());
    // printf("APB1CLK= %9lu Hz\r\n", get_APB1CLK());
    // printf("APB2CLK= %9lu Hz\r\n", get_APB2CLK());

    printf("\e[01;31m __  __ _   _ ____ ___ ____    _    _ \e[00m\r\n");
    printf("\e[01;31m|  \\/  | | | / ___|_ _/ ___|  / \\  | |\e[00m\r\n");
    printf("\e[01;31m| |\\/| | | | \\___ \\| | |     / _ \\ | |\e[00m\r\n");
    printf("\e[01;31m| |  | | |_| |___) | | |___ / ___ \\| |___ \e[00m\r\n");
    printf("\e[01;31m|_|__|_|\\___/|____/___\\____/_/_  \\_\\_____|_____ ____ \e[00m\r\n");
    printf("\e[01;31m/ ___|| ____/ _ \\| | | | ____| \\ | |/ ___| ____/ ___|\e[00m\r\n");
    printf("\e[01;31m\\___ \\|  _|| | | | | | |  _| |  \\| | |   |  _| \\___ \\\e[00m\r\n");
    printf("\e[01;31m ___) | |__| |_| | |_| | |___| |\\  | |___| |___ ___) |\e[00m\r\n");
    printf("\e[01;31m|____/|_____\\__\\_\\\\___/|_____|_| \\_|\\____|_____|____/ \e[00m\r\n");


    printf("\r\n");
    printf("TUTORIEL :\r\n");
    printf("- Chaque instruction est séparée par un ou plusieurs espaces\r\n");
    printf("- Les notes sont représentées par des lettres (correspondant à la notation anglophone) : Ex : A = La, B = Si, etc... , N = pause/silence et ? = note aléatoire (entre 300Hz et 3000Hz)\r\n");
    printf("- Un '#' peut être collé derrière la lettre pour l'élever d'un demi-ton (dièse)\r\n");
    printf("Une lettre (ou le '#') peut être suivi (toujours collé) de ':X' avec X une unité de temps compris entre 1 et 9. Par défaut (sans les ':') la note sera joué 1 unité de temps :\r\n");
    printf("Ex : \r\n\t- A:3 joue un La pendant 3 unités de temps \r\n\t- C# joue un Do# pendant 1 unité de temps");
    printf("Un chiffre (entre 0 et 9) isolé sera considéré comme un changement d'octave pour les notes suivantes. L'octave par défaut est 3 et correspond à celle du La 440Hz.\r\n");

    init_LD2();
    init_BP();
    init_buzzer();
    configuration_potentiometre();
    for(uint32_t i=0; i<SEQ_LENGTH; i++) {
        SEQ_DURATION += SEQ[i].duration*500; // SEQ_DURATION in ms
        DURATIONS[i] = SEQ_DURATION;
    }
    systick_init(SEQ_DURATION);
    init_USART();
    buttonIRQ_PB8_init();

    int modified = 0;
    uint32_t freq_systick = 1000;
    uint32_t i = 0;
    END_SEQ = 1;

    while (1){
        systick_set_frequency(mesure_potentiometre(), get_SYSCLK());
        
        if(END_SEQ) {
            END_SEQ = 0;
            printf("\r\nENTREZ UNE SEQUENCE DE NOTES : ");
            convert_buffer();
            reset_rx_buffer();
            // for(i =0; i<LENGTH_NEXT; i++){
            //     printf("%ld : %ld / %ld\r\n", i, NEXT_SEQ[i].freq, NEXT_SEQ[i].duration);
            // }
        }
    }
    return 0;
}