#include "spinlock.h"

// Атомарная функция на встроенном ассемблере:
// Кладет new_val в *ptr и возвращает старое значение *ptr за одну неделимую операцию
static inline uint32_t atomic_xchg(volatile uint32_t* ptr, uint32_t new_val) {
    uint32_t old_val;
    __asm__ __volatile__ (
        "lock xchgl %0, %1"
        : "=r"(old_val), "+m"(*ptr) // Выходные операнды: старое значение в регистр, память обновляется
        : "0"(new_val)              // Входной операнд: new_val кладется в тот же регистр
        : "memory"                  // Барьер памяти: запрещаем компилятору переставлять инструкции вокруг замка
    );
    return old_val;
}

void spinlock_init(spinlock_t* lock) {
    lock->locked = 0;
}

void spinlock_acquire(spinlock_t* lock) {
    // Крутимся в цикле («спинимся»), пока atomic_xchg не вернет 0 (то есть пока мы сами не закроем открытый замок)
    while (atomic_xchg(&lock->locked, 1) != 0) {
        // Инструкция PAUSE подсказывает процессору x86, что мы в цикле ожидания спинлока:
        // снижает энергопотребление и ускоряет выход из цикла при освобождении замка
        __asm__ __volatile__("pause");
    }
}

void spinlock_release(spinlock_t* lock) {
    // Атомарно открываем замок, записывая 0
    atomic_xchg(&lock->locked, 0);
}

