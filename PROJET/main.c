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
#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef USE_RAW_REGISTER
#define USE_RAW_REGISTER 1
#endif

uint32_t cpt_systick = 0;
uint32_t char_keyboard;

// PWM CLOCK VAR
volatile uint32_t ARR = 999;
volatile uint32_t PSC = 100;

// NOTES SEQUENCE
volatile uint32_t SEQ_LENGTH = 8;
volatile uint32_t SEQ[8] = {1200, 1400, 1600, 1800, 2000, 1800, 1600, 1400};
volatile uint32_t INDEX_SEQ = 0;

volatile uint32_t last_note_index = 0;  // Add this global variable

uint32_t get_ftimer(void) {
    uint32_t ppre1 = (RCC_CFGR >> 10) & 0x7;
    uint32_t apb1_prescaler;

    switch (ppre1){
        case 0x000: apb1_prescaler = 1; break;
        case 0x100: apb1_prescaler = 2; break;
        case 0x101: apb1_prescaler = 4; break;
        case 0x110: apb1_prescaler = 8; break;
        case 0x111: apb1_prescaler = 16; break;
        default: apb1_prescaler = 1; break;
    }

    uint32_t f_apb1 = get_SYSCLK()/apb1_prescaler;
    printf("sysclk : %ld\r\n", get_SYSCLK());
    printf("prescaler : %ld\r\n", apb1_prescaler);
    printf("%ld", f_apb1);
    uint32_t f_timer;

    //uint32_t f_apb1 = rcc_apb1_frequency;
    
    if(apb1_prescaler == 1)
        f_timer = f_apb1;
    else
        f_timer = 2*f_apb1;

    return f_timer;
}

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

void init_BP(void) {
    RCC_AHB1ENR |= 0x04;
    GPIOA_MODER &= 0xF3FFFFFF;
    GPIOA_PUPDR = (GPIOA_PUPDR & 0xF7FFFFFF) | 0x08000000;
}

void init_PWM(void){ // Channel 4 / TIMER PWM for buzzer
    
    rcc_periph_clock_enable(RCC_TIM4);

    timer_set_prescaler(TIM4, 200);
    ARR = get_ftimer() /((PSC+1) * SEQ[0]) - 1;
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

void button_irqPC13_init(void) {
#if USE_RAW_REGISTER
    RCC_APB2ENR |= 1 << 14;// char c = _getc();
        // GPIOB_ODR ^= (1 << 9);
        // for(int i=0; i<100000; i++){}
    /* set PC13 as EXTI13 input */
    SYSCFG_EXTICR4 = (SYSCFG_EXTICR4 & ~(0xf << 4)) | (0x2 << 4);
    /* Setup interrupt for EXTI13, falling edge */
    EXTI_IMR |= (1 << 13);
    EXTI_RTSR &= ~(1 << 13);
    EXTI_FTSR |= (1 << 13);
    EXTI_PR |= (1 << 13);
    /* enable EXTI15-10 IRQ PC13 */
    NVIC_ISER(40 / 32) = (1 << (40 % 32));
#else
    rcc_periph_clock_enable(RCC_SYSCFG);

    exti_select_source(EXTI13, GPIOC);

    exti_enable_request(EXTI13);
    exti_set_trigger(EXTI13, EXTI_TRIGGER_FALLING);
    exti_reset_request(EXTI13);

    nvic_enable_irq(NVIC_EXTI15_10_IRQ);
    nvic_set_priority(NVIC_EXTI15_10_IRQ, 200);
#endif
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

void init_USART(void) {
#if USE_RAW_REGISTER
    RCC_AHB1ENR |= 0x01;
    GPIOA_MODER = (GPIOA_MODER & 0xFFFFFF0F) | 0x000000A0;
    GPIOA_AFRL = (GPIOA_AFRL & 0xFFFF00FF) | 0x00007700;
    USART2_BRR = get_APB1CLK() / 9600;
    USART2_CR3 = 0;
    USART2_CR2 = 0;
    USART2_CR1 = (1 << 2) | (1 << 3) | (1 << 13);
#else
    rcc_periph_clock_enable(RCC_GPIOA);
    rcc_periph_clock_enable(RCC_USART2);
    gpio_mode_setup(GPIOA, GPIO_MODE_AF, GPIO_PUPD_NONE, GPIO2 | GPIO3);
    gpio_set_af(GPIOA, GPIO_AF7, GPIO2 | GPIO3);

    usart_set_baudrate(USART2, 9600);
    usart_set_databits(USART2, 8);
    usart_set_stopbits(USART2, USART_STOPBITS_1);
    usart_set_mode(USART2, USART_MODE_TX);
    usart_set_parity(USART2, USART_PARITY_NONE);
    usart_set_flow_control(USART2, USART_FLOWCONTROL_NONE);

    usart_enable(USART2);
#endif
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
    ARR = get_ftimer() /((PSC+1) * frequency) - 1;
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

//__attribute__((interrupt))
void sys_tick_handler() {

    // if(cpt_systick % 1000 < 500){
    //     GPIOA_BSRR = GPIO5; // LED ON
    //     change_frequency(440);
    // }
    // if(cpt_systick % 1000 >= 500){
    //     GPIOA_BSRR = GPIO5 << 16; // LED OFF
    //     change_frequency(600);
    // }

    // if(cpt_systick % (500*SEQ_LENGTH) < (500 * (INDEX_SEQ+1)) && cpt_systick % (500*SEQ_LENGTH) >= (500 * (INDEX_SEQ))){
    //     change_frequency(SEQ[INDEX_SEQ] * 100);
    //     printf("%ld\n", SEQ[INDEX_SEQ] * 100);
    //     INDEX_SEQ++;
    //     if(INDEX_SEQ == SEQ_LENGTH)
    //         INDEX_SEQ = 0;
    // }

    // cpt_systick ++;

    uint32_t current_index = (cpt_systick / 1000) % SEQ_LENGTH;
    
    if (current_index != last_note_index) {
        change_frequency(SEQ[current_index]);
        //printf("%ld\r\n", SEQ[current_index] * 100);
        last_note_index = current_index;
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
    scanf("%c", &c);
    return c;
}

/* Fonction non bloquante envoyant une chaîne par l'UART */
int _async_puts(const char *s) {
    /* Cette fonction doit utiliser un traitant d'interruption
     * pour gérer l'envoi de la chaîne s (qui doit rester
     * valide pendant tout l'envoi). Elle doit donc être
     * non bloquante (pas d'attente active non plus) et
     * renvoyer 0.
     *
     * Si une chaîne est déjà en cours d'envoi, cette
     * fonction doit renvoyer 1 (et ignorer la nouvelle
     * chaîne).
     *
     * Si s est NULL, le code de retour permet de savoir
     * si une chaîne est encore en cours d'envoi ou si
     * une nouvelle chaîne peut être envoyée.
     */
    /* À compléter */
    (void)s; // to avoid unused paramater warning
    return 0;
}

static volatile uint32_t mode = 0;

void exti15_10_isr() {
#if USE_RAW_REGISTER
    EXTI_PR |= (1 << 13); /* Clear pending register EXTIPR[13] */
#else
    exti_reset_request(EXTI13);
#endif
    mode = mode ^ 1; /* switch the mode value 0 <-> 1 */
}

int main(void) {
    printf("\e[2J\e[1;1H\r\n");
    printf("\e[01;32m*** Welcome to Nucleo F446 ! ***\e[00m\r\n");

    printf("\e[01;31m\t%08lx-%08lx-%08lx\e[00m\r\n", DESIG_UNIQUE_ID0,
           DESIG_UNIQUE_ID1, DESIG_UNIQUE_ID2);
    printf("SYSCLK = %9lu Hz\r\n", get_SYSCLK());
    printf("AHBCLK = %9lu Hz\r\n", get_AHBCLK());
    printf("APB1CLK= %9lu Hz\r\n", get_APB1CLK());
    printf("APB2CLK= %9lu Hz\r\n", get_APB2CLK());
    printf("\r\n");

    init_LD2();
    init_BP();
    init_buzzer();
    systick_init(500 * SEQ_LENGTH);
    configuration_potentiometre();

    int modified = 0;
    uint32_t freq_systick = 1000;
    int i = 0;

    while (1){
        // if(!(GPIOC_IDR & (1 << 13))){
        //     if(!modified){
        //         freq_systick += 500;
        //         systick_set_frequency(freq_systick * SEQ_LENGTH, get_SYSCLK());
        //         modified = 1;
        //         printf("%ld\n", freq_systick);
        //     }
        // } else {
        //     modified = 0;
        // }
        // printf("%ld\r\n", mesure_potentiometre());
        //printf("%ld\r\n", get_ftimer());
        systick_set_frequency(mesure_potentiometre() * SEQ_LENGTH, get_SYSCLK());
    }
    return 0;
}
