// MSXPi: primitivas de sincronizacao para bare-metal multicore (Circle).
// O libstdc++ do toolchain aarch64-none-elf nao tem gthreads, entao
// std::mutex / std::recursive_mutex / std::condition_variable nao existem.
// Estas implementacoes usam spinlocks (std::atomic) e sao seguras entre os
// 4 nucleos do Cortex-A53 (o Circle habilita caches/MMU com memoria coerente).
#ifndef MSXPI_SYNC_HH
#define MSXPI_SYNC_HH

#include <atomic>
#include <chrono>
#include <cstdint>

namespace msxpi {

inline unsigned currentCore()
{
#if defined(__aarch64__)
	uint64_t mpidr;
	asm volatile("mrs %0, mpidr_el1" : "=r"(mpidr));
	return unsigned(mpidr & 0xff);
#else
	return 0;
#endif
}

inline void cpuRelax()
{
#if defined(__aarch64__)
	asm volatile("yield" ::: "memory");
#endif
}

// tempo monotono em ns, fornecido pela camada de plataforma (sdlshim)
extern "C" uint64_t msxpi_time_ns(void);
// cede a CPU (no core 0 roda o escalonador/USB do Circle)
extern "C" void msxpi_yield(void);

} // namespace msxpi

namespace std {

class mutex {
public:
	constexpr mutex() noexcept = default;
	mutex(const mutex&) = delete;
	mutex& operator=(const mutex&) = delete;
	void lock() noexcept {
		while (flag.test_and_set(std::memory_order_acquire)) {
			while (flag.test(std::memory_order_relaxed)) msxpi::cpuRelax();
		}
	}
	bool try_lock() noexcept { return !flag.test_and_set(std::memory_order_acquire); }
	void unlock() noexcept { flag.clear(std::memory_order_release); }
private:
	std::atomic_flag flag = ATOMIC_FLAG_INIT;
};

class recursive_mutex {
public:
	constexpr recursive_mutex() noexcept = default;
	recursive_mutex(const recursive_mutex&) = delete;
	recursive_mutex& operator=(const recursive_mutex&) = delete;
	void lock() noexcept {
		unsigned me = msxpi::currentCore() + 1;
		if (owner.load(std::memory_order_relaxed) == me) { ++depth; return; }
		m.lock();
		owner.store(me, std::memory_order_relaxed);
		depth = 1;
	}
	bool try_lock() noexcept {
		unsigned me = msxpi::currentCore() + 1;
		if (owner.load(std::memory_order_relaxed) == me) { ++depth; return true; }
		if (!m.try_lock()) return false;
		owner.store(me, std::memory_order_relaxed);
		depth = 1;
		return true;
	}
	void unlock() noexcept {
		if (--depth == 0) { owner.store(0, std::memory_order_relaxed); m.unlock(); }
	}
private:
	mutex m;
	std::atomic<unsigned> owner{0};
	unsigned depth = 0;
};

enum class cv_status { no_timeout, timeout };

// variavel de condicao por contador de geracao (espera ativa com yield)
class condition_variable_any {
public:
	void notify_one() noexcept { gen.fetch_add(1, std::memory_order_release); }
	void notify_all() noexcept { gen.fetch_add(1, std::memory_order_release); }
	template<typename Lock> void wait(Lock& lock) {
		unsigned g = gen.load(std::memory_order_acquire);
		lock.unlock();
		while (gen.load(std::memory_order_acquire) == g) msxpi::msxpi_yield();
		lock.lock();
	}
	template<typename Lock, typename Pred> void wait(Lock& lock, Pred pred) {
		while (!pred()) wait(lock);
	}
	template<typename Lock, typename Rep, typename Period>
	cv_status wait_for(Lock& lock, const chrono::duration<Rep, Period>& d) {
		uint64_t deadline = msxpi::msxpi_time_ns() +
			uint64_t(chrono::duration_cast<chrono::nanoseconds>(d).count());
		unsigned g = gen.load(std::memory_order_acquire);
		lock.unlock();
		bool timeout = false;
		while (gen.load(std::memory_order_acquire) == g) {
			if (msxpi::msxpi_time_ns() >= deadline) { timeout = true; break; }
			msxpi::msxpi_yield();
		}
		lock.lock();
		return timeout ? cv_status::timeout : cv_status::no_timeout;
	}
	template<typename Lock, typename Rep, typename Period, typename Pred>
	bool wait_for(Lock& lock, const chrono::duration<Rep, Period>& d, Pred pred) {
		uint64_t deadline = msxpi::msxpi_time_ns() +
			uint64_t(chrono::duration_cast<chrono::nanoseconds>(d).count());
		while (!pred()) {
			if (msxpi::msxpi_time_ns() >= deadline) return pred();
			wait_for(lock, chrono::milliseconds(1));
		}
		return true;
	}
private:
	std::atomic<unsigned> gen{0};
};
using condition_variable = condition_variable_any;

} // namespace std

#endif
