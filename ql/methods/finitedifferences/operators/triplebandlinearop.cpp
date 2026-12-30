/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2008 Andreas Gaida
 Copyright (C) 2008 Ralph Schreyer
 Copyright (C) 2008 Klaus Spanderen
 Copyright (C) 2014 Johannes Göttker-Schnetmann

 This file is part of QuantLib, a free-software/open-source library
 for financial quantitative analysts and developers - http://quantlib.org/

 QuantLib is free software: you can redistribute it and/or modify it
 under the terms of the QuantLib license.  You should have received a
 copy of the license along with this program; if not, please email
 <quantlib-dev@lists.sf.net>. The license is also available online at
 <https://www.quantlib.org/license.shtml>.

 This program is distributed in the hope that it will be useful, but WITHOUT
 ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 FOR A PARTICULAR PURPOSE.  See the license for more details.
*/

#include <ql/methods/finitedifferences/meshers/fdmmesher.hpp>
#include <ql/methods/finitedifferences/tridiagonaloperator.hpp>
#include <ql/methods/finitedifferences/operators/fdmlinearoplayout.hpp>
#include <ql/methods/finitedifferences/operators/triplebandlinearop.hpp>
#include <algorithm>

namespace QuantLib {

    namespace {

        // Solves independent tridiagonal systems with n unknowns each by means of the Thomas
        // algorithm. The k-th unknown of all systems is stored in a row of consecutive numbers,
        // and each step is done for a whole row at once. This lets the compiler vectorize the
        // inner loops.
        void solveRows(const Real* lower, const Real* diag, const Real* upper, const Real* rhs,
                       Real a, Real b, Size n, Size systems, Real* x, Real* temp, Real* beta) {
            const auto checkBeta = [&]() {
                QL_ENSURE(std::find(beta, beta + systems, 0.0) == beta + systems,
                          "division by zero");
            };

            for (Size j=0; j < systems; ++j)
                beta[j] = a*diag[j] + b;
            checkBeta();
            for (Size j=0; j < systems; ++j) {
                beta[j] = 1.0 / beta[j];
                x[j] = rhs[j] * beta[j];
            }

            const Size size = n*systems;
            for (Size row=systems; row < size; row += systems) {
                const Size previous = row - systems;
                for (Size j=0; j < systems; ++j) {
                    temp[row+j] = a * upper[previous+j] * beta[j];
                    beta[j] = b + a * (diag[row+j] - temp[row+j] * lower[row+j]);
                }
                checkBeta();
                for (Size j=0; j < systems; ++j) {
                    beta[j] = 1.0 / beta[j];
                    x[row+j] = (rhs[row+j] - a*lower[row+j]*x[previous+j]) * beta[j];
                }
            }

            for (Size row=size-systems; row > 0; row -= systems)
                for (Size j=0; j < systems; ++j)
                    x[row-systems+j] -= temp[row+j] * x[row+j];
        }
    }

    TripleBandLinearOp::TripleBandLinearOp(
        Size direction,
        const ext::shared_ptr<FdmMesher>& mesher)
    : direction_(direction),
      i0_       (new Size[mesher->layout()->size()]),
      i2_       (new Size[mesher->layout()->size()]),
      reverseIndex_ (new Size[mesher->layout()->size()]),
      lower_    (new Real[mesher->layout()->size()]),
      diag_     (new Real[mesher->layout()->size()]),
      upper_    (new Real[mesher->layout()->size()]),
      temp_     (mesher->layout()->size()),
      mesher_(mesher) {

        std::vector<Size> newDim(mesher->layout()->dim());
        std::iter_swap(newDim.begin(), newDim.begin()+direction_);
        std::vector<Size> newSpacing = FdmLinearOpLayout(newDim).spacing();
        std::iter_swap(newSpacing.begin(), newSpacing.begin()+direction_);

        for (const auto& iter : *mesher->layout()) {
            const auto i = iter.index();

            i0_[i] = mesher->layout()->neighbourhood(iter, direction, -1);
            i2_[i] = mesher->layout()->neighbourhood(iter, direction,  1);

            const auto& coordinates = iter.coordinates();
            const auto newIndex =
                  std::inner_product(coordinates.begin(), coordinates.end(),
                                     newSpacing.begin(), Size(0));
            reverseIndex_[newIndex] = i;
        }
    }

    TripleBandLinearOp::TripleBandLinearOp(const TripleBandLinearOp& m)
    : direction_(m.direction_),
      i0_   (new Size[m.mesher_->layout()->size()]),
      i2_   (new Size[m.mesher_->layout()->size()]),
      reverseIndex_(new Size[m.mesher_->layout()->size()]),
      lower_(new Real[m.mesher_->layout()->size()]),
      diag_ (new Real[m.mesher_->layout()->size()]),
      upper_(new Real[m.mesher_->layout()->size()]),
      temp_ (m.mesher_->layout()->size()),
      mesher_(m.mesher_) {
        const auto len = m.mesher_->layout()->size();
        std::copy(m.i0_.get(), m.i0_.get() + len, i0_.get());
        std::copy(m.i2_.get(), m.i2_.get() + len, i2_.get());
        std::copy(m.reverseIndex_.get(), m.reverseIndex_.get()+len,
                  reverseIndex_.get());
        std::copy(m.lower_.get(), m.lower_.get() + len, lower_.get());
        std::copy(m.diag_.get(),  m.diag_.get() + len,  diag_.get());
        std::copy(m.upper_.get(), m.upper_.get() + len, upper_.get());
    }

    void TripleBandLinearOp::swap(TripleBandLinearOp& m) noexcept {
        mesher_.swap(m.mesher_);
        std::swap(direction_, m.direction_);

        i0_.swap(m.i0_); i2_.swap(m.i2_);
        reverseIndex_.swap(m.reverseIndex_);
        lower_.swap(m.lower_); diag_.swap(m.diag_); upper_.swap(m.upper_);
        temp_.swap(m.temp_);
    }

    void TripleBandLinearOp::axpyb(const Array& a,
                                   const TripleBandLinearOp& x,
                                   const TripleBandLinearOp& y,
                                   const Array& b) {
        const auto size = mesher_->layout()->size();

        Real *diag(diag_.get());
        Real *lower(lower_.get());
        Real *upper(upper_.get());

        const auto *y_diag (y.diag_.get());
        const auto *y_lower(y.lower_.get());
        const auto *y_upper(y.upper_.get());

        if (a.empty()) {
            if (b.empty()) {
                //#pragma omp parallel for
                for (auto i=0U; i < size; ++i) {
                    diag[i]  = y_diag[i];
                    lower[i] = y_lower[i];
                    upper[i] = y_upper[i];
                }
            }
            else {
                Array::const_iterator bptr(b.begin());
                const auto binc = (b.size() > 1) ? 1 : 0;
                //#pragma omp parallel for
                for (auto i=0U; i < size; ++i) {
                    diag[i]  = y_diag[i] + bptr[i*binc];
                    lower[i] = y_lower[i];
                    upper[i] = y_upper[i];
                }
            }
        }
        else if (b.empty()) {
            Array::const_iterator aptr(a.begin());
            const auto ainc = (a.size() > 1) ? 1 : 0;

            const auto *x_diag (x.diag_.get());
            const auto *x_lower(x.lower_.get());
            const auto *x_upper(x.upper_.get());

            //#pragma omp parallel for
            for (auto i=0U; i < size; ++i) {
                const auto s = aptr[i*ainc];
                diag[i]  = y_diag[i]  + s*x_diag[i];
                lower[i] = y_lower[i] + s*x_lower[i];
                upper[i] = y_upper[i] + s*x_upper[i];
            }
        }
        else {
            Array::const_iterator bptr(b.begin());
            const auto binc = (b.size() > 1) ? 1 : 0;

            Array::const_iterator aptr(a.begin());
            const auto ainc = (a.size() > 1) ? 1 : 0;

            const auto *x_diag (x.diag_.get());
            const auto *x_lower(x.lower_.get());
            const auto *x_upper(x.upper_.get());

            //#pragma omp parallel for
            for (auto i=0U; i < size; ++i) {
                const auto s = aptr[i*ainc];
                diag[i]  = y_diag[i]  + s*x_diag[i] + bptr[i*binc];
                lower[i] = y_lower[i] + s*x_lower[i];
                upper[i] = y_upper[i] + s*x_upper[i];
            }
        }
    }

    TripleBandLinearOp TripleBandLinearOp::add(const TripleBandLinearOp& m) const {

        TripleBandLinearOp retVal(*this);
        const auto size = mesher_->layout()->size();
        //#pragma omp parallel for
        for (auto i=0U; i < size; ++i) {
            retVal.lower_[i]= lower_[i] + m.lower_[i];
            retVal.diag_[i] = diag_[i]  + m.diag_[i];
            retVal.upper_[i]= upper_[i] + m.upper_[i];
        }

        return retVal;
    }


    TripleBandLinearOp TripleBandLinearOp::mult(const Array& u) const {

        TripleBandLinearOp retVal(*this);

        const Size size = mesher_->layout()->size();
        //#pragma omp parallel for
        for (auto i=0U; i < size; ++i) {
            const auto s = u[i];
            retVal.lower_[i]= lower_[i]*s;
            retVal.diag_[i] = diag_[i]*s;
            retVal.upper_[i]= upper_[i]*s;
        }

        return retVal;
    }

    TripleBandLinearOp TripleBandLinearOp::multR(const Array& u) const {
        const Size size = mesher_->layout()->size();
        QL_REQUIRE(u.size() == size, "inconsistent size of rhs");
        TripleBandLinearOp retVal(*this);

        #pragma omp parallel for
        for (auto i=0U; i < size; ++i) {
            const auto sm1 = i > 0? u[i-1] : 1.0;
            const auto s0 = u[i];
            const auto sp1 = i < size-1? u[i+1] : 1.0;
            retVal.lower_[i]= lower_[i]*sm1;
            retVal.diag_[i] = diag_[i]*s0;
            retVal.upper_[i]= upper_[i]*sp1;
        }

        return retVal;
    }

    TripleBandLinearOp TripleBandLinearOp::add(const Array& u) const {

        TripleBandLinearOp retVal(*this);

        const auto size = mesher_->layout()->size();
        //#pragma omp parallel for
        for (auto i=0U; i < size; ++i) {
            retVal.lower_[i]= lower_[i];
            retVal.upper_[i]= upper_[i];
            retVal.diag_[i] = diag_[i]+u[i];
        }

        return retVal;
    }

    Array TripleBandLinearOp::apply(const Array& r) const {
        QL_REQUIRE(r.size() == mesher_->layout()->size(), "inconsistent length of r");

        const auto* lptr = lower_.get();
        const auto* dptr = diag_.get();
        const auto* uptr = upper_.get();
        const auto* i0ptr = i0_.get();
        const auto* i2ptr = i2_.get();

        array_type retVal(r.size());
        const auto applyAt = [&](Size i) {
            retVal[i] = r[i0ptr[i]]*lptr[i]+r[i]*dptr[i]+r[i2ptr[i]]*uptr[i];
        };

        // Between the two ends of a line along the first direction, the neighbours of consecutive
        // points are consecutive, too. This lets the compiler vectorize the inner loop.
        const Size n = mesher_->layout()->dim()[0];
        for (Size first=0; first < retVal.size(); first += n) {
            applyAt(first);
            if (n > 2) {
                const Size i = first + 1;
                const Real *lower = lptr+i, *diag = dptr+i, *upper = uptr+i;
                const Real *r0 = r.begin()+i0ptr[i], *r1 = r.begin()+i, *r2 = r.begin()+i2ptr[i];
                Real* y = retVal.begin() + i;
                for (Size j=0; j < n-2; ++j)
                    y[j] = r0[j]*lower[j] + r1[j]*diag[j] + r2[j]*upper[j];
            }
            if (n > 1)
                applyAt(first+n-1);
        }
        return retVal;
    }

    SparseMatrix TripleBandLinearOp::toMatrix() const {
        const auto n = mesher_->layout()->size();

        SparseMatrix retVal(n, n, 3*n);
        for (auto i=0U; i < n; ++i) {
            retVal(i, i0_[i]) += lower_[i];
            retVal(i, i     ) += diag_[i];
            retVal(i, i2_[i]) += upper_[i];
        }

        return retVal;
    }


    Array TripleBandLinearOp::solve_splitting(const Array& r, Real a, Real b) const {
        QL_REQUIRE(r.size() == mesher_->layout()->size(), "inconsistent size of rhs");

#ifdef QL_EXTRA_SAFETY_CHECKS
        for (const auto& iter : *mesher_->layout()) {
            const std::vector<Size>& coordinates = iter.coordinates();
            QL_REQUIRE(   coordinates[direction_] != 0
                       || lower_[iter.index()] == 0,"removing non zero entry!");
            QL_REQUIRE(   coordinates[direction_] != mesher_->layout()->dim()[direction_]-1
                       || upper_[iter.index()] == 0,"removing non zero entry!");
        }
#endif

        const auto* lptr = lower_.get();
        const auto* dptr = diag_.get();
        const auto* uptr = upper_.get();

        const Size size = mesher_->layout()->size();
        const Size n = mesher_->layout()->dim()[direction_];
        Array result(size);

        if (direction_ != 0) {
            // consecutive points belong to different lines of the grid
            const Size stride = mesher_->layout()->spacing()[direction_];
            Array beta(stride);
            for (Size block=0; block < size; block += n*stride)
                solveRows(lptr + block, dptr + block, uptr + block, r.begin() + block, a, b,
                          n, stride, result.begin() + block, temp_.begin() + block, beta.begin());
            return result;
        }

        // Consecutive points belong to the same line of the grid. A few lines at a time are
        // copied to a workspace where they are stored as above.
        const Size batch = 16;
        Size first = 0;
        if (size >= batch*n) {
            Array lower(batch*n), diag(batch*n), upper(batch*n), rhs(batch*n), x(batch*n);
            Array beta(batch);
            for (; first + batch*n <= size; first += batch*n) {
                for (Size k=0; k < n; ++k) {
                    for (Size j=0; j < batch; ++j) {
                        const Size i = first + j*n + k;
                        lower[k*batch+j] = lptr[i];
                        diag[k*batch+j] = dptr[i];
                        upper[k*batch+j] = uptr[i];
                        rhs[k*batch+j] = r[i];
                    }
                }
                solveRows(lower.begin(), diag.begin(), upper.begin(), rhs.begin(), a, b,
                          n, batch, x.begin(), temp_.begin(), beta.begin());
                for (Size k=0; k < n; ++k)
                    for (Size j=0; j < batch; ++j)
                        result[first + j*n + k] = x[k*batch+j];
            }
        }
        for (; first < size; first += n) {
            Real beta = a*dptr[first] + b;
            QL_REQUIRE(beta != 0.0, "division by zero");
            beta = 1.0 / beta;
            result[first] = r[first] * beta;

            for (Size j=first+1; j < first+n; ++j) {
                temp_[j] = a * uptr[j-1] * beta;

                beta = b + a * (dptr[j] - temp_[j] * lptr[j]);
                QL_ENSURE(beta != 0.0, "division by zero");
                beta = 1.0 / beta;

                result[j] = (r[j] - a*lptr[j]*result[j-1]) * beta;
            }

            for (Size j=first+n-1; j > first; --j)
                result[j-1] -= temp_[j] * result[j];
        }

        return result;
    }
}
