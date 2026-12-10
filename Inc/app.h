/**
 * app.h — 应用入口：main.c 只需要调用这两个函数
 * 负责人：成员4（FSM 与系统整合）
 */
#ifndef APP_H
#define APP_H

void app_init(void);   /* 放在 main.c 的 USER CODE BEGIN 2   */
void app_loop(void);   /* 放在 main.c 的 while(1) 里（USER CODE BEGIN 3）*/

#endif /* APP_H */
