#ifndef CXX_H
#define CXX_H

// Минимальный рантайм C++ для ядра (без libstdc++, исключений и RTTI).
//
// Что работает:
//   - new / new[] / delete / delete[]   (своя куча в .bss, CXX_HEAP_SIZE байт)
//   - глобальные и статические объекты с конструкторами (cxx_init() запускает их)
//   - виртуальные функции, шаблоны, классы, constexpr, namespace, ссылки
//
// Чего нет (нужны флаги -fno-exceptions -fno-rtti, см. Makefile):
//   - throw / try / catch, dynamic_cast, typeid, стандартная библиотека

#define CXX_HEAP_SIZE (256 * 1024)

// Вызвать один раз из _start после clear_bss(): запускает конструкторы
// глобальных объектов (секции .init_array и .ctors).
void cxx_init(void);

#endif
