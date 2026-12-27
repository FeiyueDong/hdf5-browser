#pragma once

#include "app/app.hpp"

namespace h5b::browser {

// Independent H04-4 Compound Dataset viewer (structure, field selection,
// record ordering, pagination, table/detail and copy). Called from the Dataset
// view only for TypeClass::Compound; ordinary numeric/string views are untouched.
void draw_compound_dataset_view(app::App &app, doc::FileSession &session);

// Compound Attribute content (Scalar/Rank1 detail or table; Rank2+ metadata
// only) inside the existing Attribute dialog. Reuses the same model/controls.
void draw_compound_attribute_content(app::App &app, doc::FileSession &session,
                                     app::AttributeDialogState &dialog,
                                     const core::AttributeInfo &attr);

} // namespace h5b::browser
