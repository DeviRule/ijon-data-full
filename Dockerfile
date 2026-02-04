FROM ubuntu:20.04


RUN apt update && apt install -y build-essential libboost-all-dev libsdl2-dev flex bison cmake pkg-config llvm-6.0 clang-6.0 lld-6.0

RUN git clone https://github.com/RUB-SysSec/ijon.git

RUN git clone https://github.com/RUB-SysSec/ijon-data.git