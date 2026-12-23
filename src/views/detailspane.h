// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include "core/fileitem.h"

#include "base/signal.h"
#include "base/thread_pool.h"
#include "ui/scroll_view.h"

namespace fm {

class FolderModel;

// The browser's optional right-hand pane. Only the active tab's selection
// is supplied to it; hiding it drops outstanding preview requests.
class DetailsPane : public ui::ScrollView
{
public:
    DetailsPane();
    void updateSelection(FolderModel* model);

protected:
    void paint(ui::Painter& painter) override;

private:
    class Column;
    void updatePreview(const FileItemPtr& item, bool thumbnail);

    Column* m_column;
    FileItemPtr m_item;
    bool m_thumbnail = false;
    base::Subscription m_loading;
    base::Job m_textJob;
    base::Job m_imageInfoJob;
};

} // namespace fm
