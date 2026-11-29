#include "Channel.h"

#include <memory>

Channel::Channel(MarmotInteger capacity)
	: m_capacity(static_cast<MarmotWord>(capacity > 0 ? capacity : 1))
{
}

ChannelOpStatus Channel::Send(TransferPayload&& message, std::stop_token stop_token, ChannelWait wait)
{
	std::unique_lock<std::mutex> lock(m_mutex);
	const auto ready = [this]()
	{
		return m_closed || m_queue.size() < m_capacity;
	};
	if (!ready())
	{
		if (wait == ChannelWait::NonBlocking)
		{
			return ChannelOpStatus::WouldBlock;
		}
		if (!m_not_full.wait(lock, stop_token, ready))
		{
			return ChannelOpStatus::Cancelled;
		}
	}

	if (m_closed)
	{
		return ChannelOpStatus::Closed;
	}

	m_queue.push_back(std::move(message));
	m_not_empty.notify_one();
	return ChannelOpStatus::Ok;
}

ChannelReceiveResult Channel::Receive(std::stop_token stop_token, ChannelWait wait)
{
	std::unique_lock<std::mutex> lock(m_mutex);
	const auto ready = [this]()
	{
		return !m_queue.empty() || m_closed;
	};
	if (!ready())
	{
		if (wait == ChannelWait::NonBlocking)
		{
			return ChannelReceiveResult{ ChannelOpStatus::WouldBlock };
		}
		if (!m_not_empty.wait(lock, stop_token, ready))
		{
			return ChannelReceiveResult{ ChannelOpStatus::Cancelled };
		}
	}

	if (m_queue.empty())
	{
		return ChannelReceiveResult{ ChannelOpStatus::Closed, std::nullopt };
	}

	TransferPayload message = std::move(m_queue.front());
	m_queue.pop_front();
	m_not_full.notify_one();
	return ChannelReceiveResult{ ChannelOpStatus::Ok, std::move(message) };
}

void Channel::Close(bool discard)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	m_closed.store(true, std::memory_order_release);
	if (discard)
	{
		m_queue.clear();
	}
	m_not_empty.notify_all();
	m_not_full.notify_all();
}

bool Channel::IsDrained() const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	return m_closed && m_queue.empty();
}

bool Channel::IsClosed() const noexcept
{
	return m_closed.load(std::memory_order_acquire);
}

ChannelRegistry& ChannelRegistry::GetInstance()
{
	static ChannelRegistry instance;
	return instance;
}

int ChannelRegistry::CreateChannel(MarmotInteger capacity)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	const int id = m_next_id;
	m_next_id += 1;
	m_channels.emplace(id, std::make_shared<Channel>(capacity));
	return id;
}

ChannelOpStatus ChannelRegistry::Send(int channel_id, TransferPayload&& message, std::stop_token stop_token, ChannelWait wait)
{
	std::shared_ptr<Channel> channel = FindChannel(channel_id);
	if (channel == nullptr)
	{
		return ChannelOpStatus::Closed;
	}
	const ChannelOpStatus status = channel->Send(std::move(message), std::move(stop_token), wait);
	if (status == ChannelOpStatus::Ok && wait == ChannelWait::Blocking)
	{
		NotifySelectors();
	}
	return status;
}

ChannelReceiveResult ChannelRegistry::Receive(int channel_id, std::stop_token stop_token, ChannelWait wait)
{
	std::shared_ptr<Channel> channel = FindChannel(channel_id);
	if (channel == nullptr)
	{
		return ChannelReceiveResult{ ChannelOpStatus::Closed, std::nullopt };
	}

	ChannelReceiveResult result = channel->Receive(std::move(stop_token), wait);
	EraseIfDrained(channel_id, channel);
	return result;
}

ChannelSelectionResult ChannelRegistry::TryReceiveAny(std::span<const int> channels, const std::stop_token& stop)
{
	if (stop.stop_requested())
	{
		return ChannelSelectionResult{ 0u, { ChannelOpStatus::Cancelled } };
	}
	for (size_t index = 0u; index < channels.size(); ++index)
	{
		ChannelReceiveResult result = Receive(channels[index], stop, ChannelWait::NonBlocking);
		if (result.m_status != ChannelOpStatus::WouldBlock)
		{
			return ChannelSelectionResult{ index, std::move(result) };
		}
	}
	return ChannelSelectionResult{ 0u, { ChannelOpStatus::WouldBlock } };
}

ChannelSelectionResult ChannelRegistry::ReceiveAnyUntil(std::span<const int> channels, Clock::time_point deadline, const std::stop_token& stop)
{
	std::unique_lock<std::mutex> lock(m_selection_mutex);
	ChannelSelectionResult result;
	const bool ready = m_selection_changed.wait_until(lock, stop, deadline, [&]()
	{
		result = TryReceiveAny(channels, stop);
		return result.m_receive.m_status != ChannelOpStatus::WouldBlock;
	});
	if (!ready)
	{
		return ChannelSelectionResult{ 0u, { stop.stop_requested() ? ChannelOpStatus::Cancelled : ChannelOpStatus::TimedOut } };
	}
	return result;
}

void ChannelRegistry::NotifySelectors()
{
	// Pair with the readiness scan and wait so a send cannot slip between them.
	const std::lock_guard<std::mutex> lock(m_selection_mutex);
	m_selection_changed.notify_all();
}

void ChannelRegistry::Close(int channel_id, bool discard)
{
	std::shared_ptr<Channel> channel = FindChannel(channel_id);
	if (channel != nullptr)
	{
		channel->Close(discard);
		EraseIfDrained(channel_id, channel);
		NotifySelectors();
	}
}

size_t ChannelRegistry::GetChannelCount() const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	return m_channels.size();
}

std::shared_ptr<Channel> ChannelRegistry::FindChannel(int channel_id) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	std::unordered_map<int, std::shared_ptr<Channel>>::const_iterator channel_it = m_channels.find(channel_id);
	if (channel_it == m_channels.end())
	{
		return nullptr;
	}
	return channel_it->second;
}

// Lock order: registry mutex, then channel mutex (via IsDrained). Channel must never call back into the registry.
void ChannelRegistry::EraseIfDrained(int channel_id, const std::shared_ptr<Channel>& channel)
{
	if (!channel->IsClosed())
	{
		return;
	}

	std::lock_guard<std::mutex> lock(m_mutex);
	std::unordered_map<int, std::shared_ptr<Channel>>::iterator channel_it = m_channels.find(channel_id);
	if (channel_it != m_channels.end() && channel_it->second->IsDrained())
	{
		m_channels.erase(channel_it);
	}
}
