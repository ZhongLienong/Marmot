#pragma once

#include "Interpreter/ValueTransfer/ValueTransfer.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stop_token>
#include <unordered_map>

enum class ChannelOpStatus
{
	Ok,
	Closed,
	Cancelled,
	WouldBlock,
	TimedOut
};

enum class ChannelWait
{
	Blocking,
	NonBlocking
};

struct ChannelReceiveResult
{
	ChannelOpStatus m_status = ChannelOpStatus::Closed;
	std::optional<TransferPayload> m_value = std::nullopt;
};

struct ChannelSelectionResult
{
	size_t m_index = 0u;
	ChannelReceiveResult m_receive;
};

class Channel
{
public:
	explicit Channel(MarmotInteger capacity);

	// A send that would block leaves the message with the caller.
	ChannelOpStatus Send(TransferPayload&& message, std::stop_token stop_token, ChannelWait wait = ChannelWait::Blocking);

	ChannelReceiveResult Receive(std::stop_token stop_token, ChannelWait wait = ChannelWait::Blocking);

	void Close(bool discard = false);

	bool IsDrained() const;

	bool IsClosed() const noexcept;

private:
	mutable std::mutex m_mutex;
	std::condition_variable_any m_not_empty;
	std::condition_variable_any m_not_full;
	std::deque<TransferPayload> m_queue;
	const MarmotWord m_capacity;
	// Written under m_mutex, so the waits see it, and read without it so the
	// registry is locked only for a channel that may need reclaiming.
	std::atomic<bool> m_closed{ false };
};

class ChannelRegistry
{
public:
	using Clock = std::chrono::steady_clock;

	ChannelRegistry() = default;
	static ChannelRegistry& GetInstance();

	int CreateChannel(MarmotInteger capacity);

	ChannelOpStatus Send(int channel_id, TransferPayload&& message, std::stop_token stop_token, ChannelWait wait = ChannelWait::Blocking);

	ChannelReceiveResult Receive(int channel_id, std::stop_token stop_token, ChannelWait wait = ChannelWait::Blocking);

	ChannelSelectionResult TryReceiveAny(std::span<const int> channels, const std::stop_token& stop);
	ChannelSelectionResult ReceiveAnyUntil(std::span<const int> channels, Clock::time_point deadline, const std::stop_token& stop);

	void Close(int channel_id, bool discard = false);

	size_t GetChannelCount() const;

private:

	mutable std::mutex m_mutex;
	std::unordered_map<int, std::shared_ptr<Channel>> m_channels;
	int m_next_id = 1;
	std::mutex m_selection_mutex;
	std::condition_variable_any m_selection_changed;

	void NotifySelectors();
	std::shared_ptr<Channel> FindChannel(int channel_id) const;

	void EraseIfDrained(int channel_id, const std::shared_ptr<Channel>& channel);
};
