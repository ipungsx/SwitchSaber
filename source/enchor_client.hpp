#pragma once

#include "types.hpp"
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ss {

class EnchorClient {
public:
    static constexpr int kPerPage = 15;

    EnchorClient();
    ~EnchorClient();

    const std::string& getSongsDirectory() const { return m_songsDir; }

    void searchAsync(const std::string& query, int page = 1);
    void downloadAsync(const EnchorSongInfo& song);
    void previewAsync(const EnchorSongInfo& song);
    void markNotDownloaded(const std::string& md5);

    bool isBusy() const { return m_busy.load(); }
    bool isPreviewLoading() const { return m_previewLoading.load(); }
    float getDownloadProgress() const { return m_progress.load(); }
    int getTotalResults() const { return m_totalResults.load(); }
    int getCurrentPage() const { return m_currentPage.load(); }
    int getTotalPages() const { return m_totalPages.load(); }
    std::string getStatusMessage() const;

    std::vector<EnchorSongInfo> getResults() const;
    bool consumeDownloadComplete(std::string& outSavedPath);
    bool consumePreviewReady(std::vector<AudioStemData>& outStems, std::string& outSongName);

private:
    void ensureSongsDirectory();
    bool fileExists(const std::string& path) const;

    std::string                 m_songsDir = "sdmc:/switch/SwitchSaber/songs";
    std::atomic<bool>           m_cancel{false};
    std::atomic<bool>           m_busy{false};
    std::atomic<bool>           m_previewLoading{false};
    std::atomic<float>          m_progress{0.0f};
    std::atomic<bool>           m_downloadFinished{false};
    std::atomic<bool>           m_previewReady{false};
    std::atomic<int>            m_totalResults{0};
    std::atomic<int>            m_currentPage{1};
    std::atomic<int>            m_totalPages{1};
    mutable std::mutex          m_mutex;
    std::string                 m_status = "Press Y to search, X to preview, A to download";
    std::string                 m_lastSavedPath;
    std::string                 m_previewSongName;
    std::vector<AudioStemData>  m_previewStems;
    std::vector<EnchorSongInfo> m_results;
    std::thread                 m_worker;
};

} // namespace ss
