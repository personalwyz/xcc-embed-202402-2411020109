# UartDhtWeb — 串口上报 + 电脑网关 + 手机网页监测

本工程实现"开发板采集 → USART1/USB → 电脑串口网关 → HTTP → 手机浏览器"的完整链路。
开发板本身**不需要 Wi-Fi**，网络工作全部由电脑上的上位机承担。

## 目录结构

```
D:\STM32\Labs\999\
├── firmware\                     Keil5 工程（STM32F407ZET6）
│   ├── Core\Src\app.c            协议上报 + 本地显示（本次主要改动）
│   ├── Core\Inc\dht11.h          板载 DHT11 驱动接口
│   ├── Drivers\                  HAL / CMSIS
│   ├── MDK-ARM\UartDhtWeb.uvprojx
│   ├── MDK-ARM\UartDhtWeb\       已编译固件（axf / hex）
│   └── UartDhtWeb.ioc            CubeMX 配置
├── host\                         电脑上位机
│   ├── server.py                 串口采集 + 缓存 + HTTP + 校时
│   ├── selftest.py               离线自检（不需要硬件）
│   ├── requirements.txt
│   └── static\index.html         手机页面（深色科技风）
├── README.md
└── 实验报告.md
```

## 一、设备端：编译与下载

1. 用 Keil5 打开 `firmware\MDK-ARM\UartDhtWeb.uvprojx`。
2. F7 编译。预期 `0 Error(s)`，Code 约 10 KB（远低于免费版 32 KB 上限）。
3. Debug 选择 **CMSIS-DAP**、SW 接口，时钟 **1 MHz**（工程已按此配置），
   Flash 算法 `STM32F4xx_512.FLM`，起始 `0x08000000`、长度 `0x80000`。
4. Download 下载 → 退出调试 → 复位，确认 LCD、数码管、DHT11 独立运行。

也可以直接下载已生成的 `firmware\MDK-ARM\UartDhtWeb\UartDhtWeb.hex`。

> 本机 AC6 无授权，工程按 **AC5 (V5.06u3)** 配置，C99 写法，两种编译器均可编译。

## 二、电脑端：启动上位机

```powershell
cd D:\STM32\Labs\999\host
py -m pip install -r requirements.txt
py server.py --list                 # 查实际 COM 号
py server.py --port COM5            # 换成你的端口
py server.py --port COM5 --http-port 8765
```

**启动前必须关闭串口助手**——一个 COM 只能被一个程序占用。

启动成功会打印：

```
[link] 已打开 COM5 @ 115200
[http] 监听 0.0.0.0:8765
[http] 本机浏览器 : http://127.0.0.1:8765/
[http] 手机浏览器 : http://<电脑局域网IP>:8765/
```

## 三、访问方式

| 访问位置 | 地址 | 说明 |
|---|---|---|
| 同一台电脑 | `http://127.0.0.1:8765/` | 走回环，不经过 Wi-Fi |
| 手机 | `http://<电脑IP>:8765/` | 走热点局域网 |

查电脑在热点网段的 IP：

```powershell
ipconfig
```

找到与手机热点对应的无线网卡，记下 IPv4 地址（如 `192.168.43.123`）。
**不要**使用校园网或其它网卡的地址。

## 四、端口说明

| 端口 | 本方案用途 |
|---|---|
| **8765** | HTTP 服务：页面 `/`、数据 `/api/data`、校时 `/api/sync` |
| 9000 | 本次**未使用**。课程资料中为其它接入方案预留 |
| 8766 | 本次**未使用**。课程资料中为备用数据端口预留 |

本方案只监听 8765。若教师对 9000/8766 另有指定，以教师说明为准。

## 五、防火墙放行（首次需要）

Windows 默认拦截入站，手机访问会超时。以**管理员**身份执行：

```powershell
netsh advfirewall firewall add rule name="UartDhtWeb 8765" dir=in action=allow protocol=TCP localport=8765
```

删除规则：

```powershell
netsh advfirewall firewall delete rule name="UartDhtWeb 8765"
```

**不需要关闭整个防火墙。**

## 六、热点

两种方式都可以，本机已连手机热点属于第一种：

- 手机开热点，电脑连（本次采用）：手机访问电脑在热点网段的 IP。
- 电脑开热点，手机连：手机访问电脑热点网卡的 IP（通常是 `192.168.137.1`）。

## 七、协议一览

设备 → 电脑（USART1，115200 8N1，`\n` 结尾）：

| 消息 | 示例 | 含义 |
|---|---|---|
| 启动 | `Hello World` | 上电/复位，电脑据此清除旧校时提示 |
| 字节应答 | `ACK,17` | 每处理一个收到字节回一条 |
| 有效采样 | `ENV,12,14.2,58.0,OK` | 序号、温度、湿度、状态 |
| 采样失败 | `ERR,DHT11,3` | 3=校验错，2=脉宽错，1=超时 |
| 校时结果 | `TIME,OK` / `TIME,INVALID` | 实际日期包是否被接受 |

电脑 → 设备（校时）：7 字节二进制，无帧头

```
年%100, 月, 日, 星期(1-7), 时, 分, 秒
例 2026-11-28 星期六 09:41:33 -> 1A 0B 1C 06 09 29 21
```

## 八、校时重同步（为什么先发 0xFF）

七字节下行没有帧头。如果设备之前残留 1 个字节，日期包会整体错位，
合法日期也会被判 `TIME,INVALID`。上位机的处理：

1. 发 **7 个 `0xFF`**，观察 `TIME,INVALID` 出现在第 **N** 个 ACK 之后；
2. 补发 **N mod 7** 个 `0xFF`，清空下一包边界；
3. 发真实 7 字节，只采用这一次的 `TIME,OK/INVALID`；
4. 整个过程共用 **3 秒**超时。

选 `0xFF` 而不是 `0x00`，是因为 `0xFF` 在每个字段都越界（年 255、月 255…），
探测包一定非法、不会写入半个日期；而 `0x00` 的"年=0、月=0"虽然也非法，
但语义上更接近有效值，容易与其他状态混淆。

`POST /api/sync` 返回的 **HTTP 202 只表示请求已排队**，不代表校时成功。
只有 `/api/data` 里 `sync.state == "ok"` 才是设备确认成功。

## 九、状态字段

| 字段 | 含义 |
|---|---|
| `connected` | 串口是否打开 |
| `sensor_status` | `ok` / `err` / `wait`，最近一次采集结果 |
| `stale` | 超过 7 秒无有效样本 |
| `rx_time` | 电脑**收到**最后一条有效样本的时间 |
| `seq` | 设备端样本序号 |
| `history` | 最近样本，最多 180 条，重启清空 |

注意：`rx_time` 是电脑接收时间，与开发板 LCD 上的软件时钟是**两件事**。

## 十、离线自检（不需要硬件）

```powershell
cd D:\STM32\Labs\999\host
py selftest.py
```

会验证：ENV 解析、ERR 保留旧值、7 秒过期、180 条上限、
以及 0—6 字节六种偏移的校时重同步。全部通过才说明上位机逻辑正确
（**不等于实板验证**）。

## 十一、排错顺序

先设备、再电脑、最后网络：

| 现象 | 优先检查 |
|---|---|
| LCD 不亮或时钟不走 | 固件是否下载成功、是否停在断点 |
| 串口没有 ENV | COM 号、串口助手是否还占用、PA9/PA10 |
| 有 ACK 没有 ENV | DHT11 上电等待 2 秒、PC13、采样周期 |
| 本机网页打不开 | 服务是否启动、8765 是否被占用 |
| 本机能开、手机不能 | 热点网段 IP、防火墙入站规则 |
| 校时提示 INVALID | 先看探测阶段的 N，再看实际包 payload |
| 拔插 USB 后不恢复 | 端口名是否变了，重启时用新端口 |

端口被占用：

```powershell
netstat -ano | findstr :8765
taskkill /PID <PID> /F
```
