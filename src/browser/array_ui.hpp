#pragma once

#include "app/app.hpp"

namespace h5b::browser {

// Independent H04-5 Array Dataset viewer (Scalar detail, Rank 1 paged table,
// Rank 2+ metadata only). Called only for TypeClass::Array; ordinary numeric
// and Compound viewers are untouched.
void draw_array_dataset_view(app::App &app, doc::FileSession &session);

// Array Attribute content (Scalar/Rank 1 detail/table with explicit budget and
// Rank 2+ metadata only) inside the existing Attribute dialog.
void draw_array_attribute_content(app::App &app, doc::FileSession &session,
                                  app::AttributeDialogState &dialog,
                                  const core::AttributeInfo &attr);

} // namespace h5b::browser
