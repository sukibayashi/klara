//! One 10 ms, 48 kHz mono frame per call. The model is linked into the executable.
use df::tract::{DfParams, DfTract, RuntimeParams};
use ndarray::{ArrayView2, ArrayViewMut2};
use std::panic::{catch_unwind, AssertUnwindSafe};
use std::ptr;

#[no_mangle]
pub extern "C" fn klara_df_create() -> *mut DfTract {
    let created = catch_unwind(|| DfTract::new(DfParams::default(), &RuntimeParams::default()));
    match created {
        Ok(Ok(state)) if state.sr == 48_000 && state.hop_size == 480 => Box::into_raw(Box::new(state)),
        _ => ptr::null_mut(),
    }
}

/// # Safety
/// The caller owns a live state and provides separate 480-sample buffers.
#[no_mangle]
pub unsafe extern "C" fn klara_df_process(
    state: *mut DfTract,
    input: *const f32,
    output: *mut f32,
    limit: f32,
    beta: f32,
) -> bool {
    catch_unwind(AssertUnwindSafe(|| {
        let model = &mut *state;
        model.set_atten_lim(limit);
        model.set_pf_beta(beta);
        let read = ArrayView2::from_shape_ptr((1, 480), input);
        let write = ArrayViewMut2::from_shape_ptr((1, 480), output);
        model.process(read, write).is_ok()
    }))
    .unwrap_or(false)
}

/// # Safety
/// The state was returned by klara_df_create and is no longer in use.
#[no_mangle]
pub unsafe extern "C" fn klara_df_destroy(state: *mut DfTract) {
    drop(Box::from_raw(state));
}
