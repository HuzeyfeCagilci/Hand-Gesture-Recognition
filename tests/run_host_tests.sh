#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build/host-tests
flags=(-std=c11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined
       -Wno-pointer-to-int-cast -Wno-int-to-pointer-cast
       -DSTM32L476xx -DUSE_HAL_DRIVER -DUSE_NUCLEO_64
       -I Core/Inc -I Drivers/STM32L4xx_HAL_Driver/Inc
       -I Drivers/BSP/STM32L4xx_Nucleo
       -I Drivers/CMSIS/Device/ST/STM32L4xx/Include -I Drivers/CMSIS/Include)
"${CC:-gcc}" "${flags[@]}" Core/Src/audio_dsp.c tests/audio_dsp_test.c \
    -lm -o build/host-tests/audio_dsp_test
"${CC:-gcc}" "${flags[@]}" Core/Src/audio_dsp.c tests/mic_capture_test.c \
    -lm -o build/host-tests/mic_capture_test
"${CC:-gcc}" "${flags[@]}" tests/tone_playback_test.c \
    -lm -o build/host-tests/tone_playback_test
"${CC:-gcc}" "${flags[@]}" tests/mic_range_test.c \
    -lm -o build/host-tests/mic_range_test
"${CC:-gcc}" "${flags[@]}" -DMIC_RANGE_TEST Core/Src/audio_dsp.c tests/mic_capture_test.c \
    -lm -o build/host-tests/mic_capture_48k_test
"${CC:-gcc}" "${flags[@]}" Core/Src/audio_dsp.c tests/mic_range_dsp_test.c \
    -lm -o build/host-tests/mic_range_dsp_test
"${CC:-gcc}" "${flags[@]}" -DMIC_RECORD Core/Src/mic_record.c tests/mic_record_test.c \
    -o build/host-tests/mic_record_test
# LeakSanitizer cannot operate under the execution environment's ptrace.
# AddressSanitizer and UndefinedBehaviorSanitizer remain enabled.
ASAN_OPTIONS=detect_leaks=0 build/host-tests/audio_dsp_test
ASAN_OPTIONS=detect_leaks=0 build/host-tests/mic_capture_test
ASAN_OPTIONS=detect_leaks=0 build/host-tests/tone_playback_test
ASAN_OPTIONS=detect_leaks=0 build/host-tests/mic_range_test
ASAN_OPTIONS=detect_leaks=0 build/host-tests/mic_capture_48k_test
ASAN_OPTIONS=detect_leaks=0 build/host-tests/mic_range_dsp_test
ASAN_OPTIONS=detect_leaks=0 build/host-tests/mic_record_test | python3 tests/record_test.py
"${CC:-gcc}" "${flags[@]}" -DMIC_RECORD -DWATCHHAND_FMCW Core/Src/mic_record.c \
    tests/watchhand_test.c -lm -o build/host-tests/watchhand_test
ASAN_OPTIONS=detect_leaks=0 build/host-tests/watchhand_test | python3 tests/watchhand_test.py
"${CC:-gcc}" "${flags[@]}" -DMIC_RECORD -DWATCHHAND_FMCW -DMIC_BANDPASS \
    Core/Src/mic_record.c Core/Src/mic_bandpass.c tests/watchhand_test.c \
    -lm -o build/host-tests/stm32_filter_test
# The reference needs SciPy from the notebook environment.
python_ref=python3
if [[ -x .venv/bin/python ]]; then python_ref=.venv/bin/python
elif [[ -x build/record-venv/bin/python ]]; then python_ref=build/record-venv/bin/python
fi
ASAN_OPTIONS=detect_leaks=0 build/host-tests/stm32_filter_test | "$python_ref" tests/stm32_filter_test.py
"$python_ref" tests/echo_profile_test.py
"${CC:-gcc}" "${flags[@]}" -DMIC_RECORD -DWATCHHAND_FMCW -DMIC_BANDPASS -DECHO_TENSOR \
    Core/Src/mic_record.c Core/Src/mic_bandpass.c Core/Src/echo_tensor.c \
    tests/watchhand_test.c -lm -o build/host-tests/echo_tensor_test
ASAN_OPTIONS=detect_leaks=0 build/host-tests/echo_tensor_test | "$python_ref" tests/echo_tensor_test.py
"${CC:-gcc}" "${flags[@]}" -DMIC_RECORD -DMIC_STEREO Core/Src/mic_record.c \
    tests/mic_record_test.c -o build/host-tests/stereo_record_test
ASAN_OPTIONS=detect_leaks=0 build/host-tests/stereo_record_test | "$python_ref" tests/stereo_record_test.py
"${CC:-gcc}" "${flags[@]}" -DMIC_RECORD -DMIC_STEREO -DWATCHHAND_FMCW \
    Core/Src/mic_record.c tests/watchhand_test.c -lm -o build/host-tests/stereo_fmcw_test
ASAN_OPTIONS=detect_leaks=0 build/host-tests/stereo_fmcw_test | "$python_ref" tests/stereo_record_test.py --fmcw
"$python_ref" tests/wav_test.py
