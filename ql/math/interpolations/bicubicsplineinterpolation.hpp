/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2003 Ferdinando Ametrano
 Copyright (C) 2004 StatPro Italia srl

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

/*! \file bicubicsplineinterpolation.hpp
    \brief bicubic spline interpolation between discrete points
*/

#ifndef quantlib_bicubic_spline_interpolation_hpp
#define quantlib_bicubic_spline_interpolation_hpp

#include <ql/errors.hpp>
#include <ql/math/comparison.hpp>
// Retained for transitive include compatibility with downstream callers.
#include <ql/math/interpolations/cubicinterpolation.hpp>
#include <ql/math/interpolations/interpolation2d.hpp>
#include <iterator>
#include <type_traits>
#include <vector>

namespace QuantLib {

    namespace detail {

        class BicubicSplineDerivatives {
          public:
            virtual ~BicubicSplineDerivatives() = default;
            virtual Real derivativeX(Real x, Real y) const = 0;
            virtual Real derivativeY(Real x, Real y) const = 0;
            virtual Real derivativeXY(Real x, Real y) const = 0;
            virtual Real secondDerivativeX(Real x, Real y) const = 0;
            virtual Real secondDerivativeY(Real x, Real y) const = 0;
        };

        //! Pre-factored tridiagonal system for a 1D natural cubic spline
        //! (Spline with zero second-derivative boundary conditions), matching
        //! CubicInterpolation's equations so multiple right-hand sides on the
        //! same knot grid can share a single O(n) Thomas factorization.
        class NaturalCubicSplineFactor {
          public:
            template <class I>
            explicit NaturalCubicSplineFactor(I begin, I end) {
                static_assert(std::is_base_of<std::random_access_iterator_tag,
                                              typename std::iterator_traits<I>::iterator_category>::value,
                              "random-access iterator required");
                const auto dist = std::distance(begin, end);
                QL_REQUIRE(dist >= 2,
                           "at least 2 points are required for natural cubic spline");
                n_ = static_cast<Size>(dist);
                dx_.resize(n_ - 1);
                invDx_.resize(n_ - 1);
                invDx2_.resize(n_ - 1);
                lower_.resize(n_ - 1);
                invBet_.resize(n_);
                mult_.resize(n_);
                for (Size i = 0; i < n_ - 1; ++i) {
                    dx_[i] = begin[i + 1] - begin[i];
                    QL_REQUIRE(dx_[i] > 0.0, "unsorted values");
                    invDx_[i] = Real(1.0) / dx_[i];
                    invDx2_[i] = invDx_[i] * invDx_[i];
                }

                Real bet = Real(2.0);
                invBet_[0] = Real(1.0) / bet;
                for (Size i = 1; i < n_; ++i) {
                    const Real upperPrev = (i == 1) ? Real(1.0) : dx_[i - 2];
                    mult_[i] = upperPrev * invBet_[i - 1];
                    lower_[i - 1] = (i == n_ - 1) ? Real(1.0) : dx_[i];
                    const Real diag = (i == n_ - 1) ? Real(2.0) : Real(2.0 * (dx_[i] + dx_[i - 1]));
                    bet = diag - lower_[i - 1] * mult_[i];
                    QL_ENSURE(bet > 0.0 && !close(bet, 0.0), "division by zero");
                    invBet_[i] = Real(1.0) / bet;
                }
            }

            template <class YIter, class OutIter>
            void solveCoefficients(YIter yBegin, OutIter a, OutIter b, OutIter c) const {
                Real slopePrev = (yBegin[1] - yBegin[0]) * invDx_[0];
                Real sPrev = (3.0 * slopePrev) * invBet_[0];
                a[0] = sPrev;

                for (Size i = 1; i < n_ - 1; ++i) {
                    const Real slopeCurr = (yBegin[i + 1] - yBegin[i]) * invDx_[i];
                    const Real rhs = 3.0 * (dx_[i] * slopePrev + dx_[i - 1] * slopeCurr);
                    const Real sCurr = (rhs - lower_[i - 1] * sPrev) * invBet_[i];
                    a[i] = sCurr;
                    slopePrev = slopeCurr;
                    sPrev = sCurr;
                }
                a[n_ - 1] = (3.0 * slopePrev - lower_[n_ - 2] * sPrev) * invBet_[n_ - 1];

                for (Size i = n_ - 2; i > 0; --i)
                    a[i] -= mult_[i + 1] * a[i + 1];
                a[0] -= mult_[1] * a[1];

                Real yPrev = yBegin[0];
                for (Size i = 0; i < n_ - 1; ++i) {
                    const Real yCurr = yBegin[i + 1];
                    const Real slope = (yCurr - yPrev) * invDx_[i];
                    yPrev = yCurr;
                    const Real si = a[i];
                    const Real si1 = a[i + 1];
                    b[i] = (3.0 * slope - si1 - 2.0 * si) * invDx_[i];
                    c[i] = (si1 + si - 2.0 * slope) * invDx2_[i];
                }
            }

            //! Solve four right-hand sides simultaneously in a single pass over
            //! the tridiagonal factor and grid geometry (division-free).
            template <class Y0, class Y1, class Y2, class Y3,
                      class A0, class A1, class A2, class A3,
                      class B0, class B1, class B2, class B3,
                      class C0, class C1, class C2, class C3>
            void solveCoefficients4(Y0 y0, Y1 y1, Y2 y2, Y3 y3,
                                    A0 a0, A1 a1, A2 a2, A3 a3,
                                    B0 b0, B1 b1, B2 b2, B3 b3,
                                    C0 c0, C1 c1, C2 c2, C3 c3) const {
                Real s0p = (y0[1] - y0[0]) * invDx_[0];
                Real s1p = (y1[1] - y1[0]) * invDx_[0];
                Real s2p = (y2[1] - y2[0]) * invDx_[0];
                Real s3p = (y3[1] - y3[0]) * invDx_[0];

                Real ib = invBet_[0];
                Real t0 = (3.0 * s0p) * ib;
                Real t1 = (3.0 * s1p) * ib;
                Real t2 = (3.0 * s2p) * ib;
                Real t3 = (3.0 * s3p) * ib;
                a0[0] = t0;
                a1[0] = t1;
                a2[0] = t2;
                a3[0] = t3;

                for (Size i = 1; i < n_ - 1; ++i) {
                    const Real invH = invDx_[i];
                    const Real s0c = (y0[i + 1] - y0[i]) * invH;
                    const Real s1c = (y1[i + 1] - y1[i]) * invH;
                    const Real s2c = (y2[i + 1] - y2[i]) * invH;
                    const Real s3c = (y3[i + 1] - y3[i]) * invH;

                    const Real dxCurr = dx_[i];
                    const Real dxPrev = dx_[i - 1];
                    const Real low = lower_[i - 1];
                    const Real invB = invBet_[i];

                    const Real n0 = (3.0 * (dxCurr * s0p + dxPrev * s0c) - low * t0) * invB;
                    const Real n1 = (3.0 * (dxCurr * s1p + dxPrev * s1c) - low * t1) * invB;
                    const Real n2 = (3.0 * (dxCurr * s2p + dxPrev * s2c) - low * t2) * invB;
                    const Real n3 = (3.0 * (dxCurr * s3p + dxPrev * s3c) - low * t3) * invB;

                    a0[i] = n0;
                    a1[i] = n1;
                    a2[i] = n2;
                    a3[i] = n3;

                    s0p = s0c; s1p = s1c; s2p = s2c; s3p = s3c;
                    t0 = n0;   t1 = n1;   t2 = n2;   t3 = n3;
                }

                {
                    const Real low = lower_[n_ - 2];
                    const Real invB = invBet_[n_ - 1];
                    t0 = (3.0 * s0p - low * t0) * invB;
                    t1 = (3.0 * s1p - low * t1) * invB;
                    t2 = (3.0 * s2p - low * t2) * invB;
                    t3 = (3.0 * s3p - low * t3) * invB;
                    a0[n_ - 1] = t0;
                    a1[n_ - 1] = t1;
                    a2[n_ - 1] = t2;
                    a3[n_ - 1] = t3;
                }

                for (Size i = n_ - 2; i > 0; --i) {
                    const Real m = mult_[i + 1];
                    t0 = a0[i] - m * a0[i + 1];
                    t1 = a1[i] - m * a1[i + 1];
                    t2 = a2[i] - m * a2[i + 1];
                    t3 = a3[i] - m * a3[i + 1];
                    a0[i] = t0;
                    a1[i] = t1;
                    a2[i] = t2;
                    a3[i] = t3;
                }
                {
                    const Real m = mult_[1];
                    t0 = a0[0] - m * a0[1];
                    t1 = a1[0] - m * a1[1];
                    t2 = a2[0] - m * a2[1];
                    t3 = a3[0] - m * a3[1];
                    a0[0] = t0;
                    a1[0] = t1;
                    a2[0] = t2;
                    a3[0] = t3;
                }

                Real y0p = y0[0], y1p = y1[0], y2p = y2[0], y3p = y3[0];
                for (Size i = 0; i < n_ - 1; ++i) {
                    const Real invH = invDx_[i];
                    const Real invH2 = invDx2_[i];

                    const Real sl0 = (y0[i + 1] - y0p) * invH; y0p = y0[i + 1];
                    const Real sl1 = (y1[i + 1] - y1p) * invH; y1p = y1[i + 1];
                    const Real sl2 = (y2[i + 1] - y2p) * invH; y2p = y2[i + 1];
                    const Real sl3 = (y3[i + 1] - y3p) * invH; y3p = y3[i + 1];

                    b0[i] = (3.0 * sl0 - a0[i + 1] - 2.0 * t0) * invH;
                    b1[i] = (3.0 * sl1 - a1[i + 1] - 2.0 * t1) * invH;
                    b2[i] = (3.0 * sl2 - a2[i + 1] - 2.0 * t2) * invH;
                    b3[i] = (3.0 * sl3 - a3[i + 1] - 2.0 * t3) * invH;

                    c0[i] = (a0[i + 1] + t0 - 2.0 * sl0) * invH2;
                    c1[i] = (a1[i + 1] + t1 - 2.0 * sl1) * invH2;
                    c2[i] = (a2[i + 1] + t2 - 2.0 * sl2) * invH2;
                    c3[i] = (a3[i + 1] + t3 - 2.0 * sl3) * invH2;

                    t0 = a0[i + 1];
                    t1 = a1[i + 1];
                    t2 = a2[i + 1];
                    t3 = a3[i + 1];
                }
            }

          private:
            Size n_;
            std::vector<Real> dx_, invDx_, invDx2_, lower_, invBet_, mult_;
        };

        //! Bicubic polynomial coefficients for one grid cell [x_i, x_{i+1}] x [y_j, y_{j+1}].
        //! coeff[p][q] multiplies (x - x_i)^p * (y - y_j)^q for p,q in {0,1,2,3}.
        struct BicubicCell {
            Real coeff[4][4];
        };

        template <class I1, class I2, class M>
        class BicubicSplineImpl
            : public Interpolation2D::templateImpl<I1,I2,M>,
              public BicubicSplineDerivatives {
          public:
            BicubicSplineImpl(const I1& xBegin, const I1& xEnd,
                              const I2& yBegin, const I2& yEnd,
                              const M& zData)
            : Interpolation2D::templateImpl<I1,I2,M>(xBegin,xEnd,
                                                     yBegin,yEnd,
                                                     zData) {
                BicubicSplineImpl::calculate();
            }
            void calculate() override {
                const auto nxDist = std::distance(this->xBegin_, this->xEnd_);
                const auto nyDist = std::distance(this->yBegin_, this->yEnd_);
                QL_REQUIRE(nxDist >= 2,
                           "at least 2 x points are required for bicubic spline");
                QL_REQUIRE(nyDist >= 2,
                           "at least 2 y points are required for bicubic spline");
                const Size nx = static_cast<Size>(nxDist);
                const Size ny = static_cast<Size>(nyDist);
                QL_REQUIRE(nx == this->zData_.columns(),
                           "mismatch between x grid (" << nx
                           << ") and zData columns (" << this->zData_.columns() << ")");
                QL_REQUIRE(ny == this->zData_.rows(),
                           "mismatch between y grid (" << ny
                           << ") and zData rows (" << this->zData_.rows() << ")");

                const NaturalCubicSplineFactor xFactor(this->xBegin_, this->xEnd_);
                const NaturalCubicSplineFactor yFactor(this->yBegin_, this->yEnd_);

                const Size xCells = nx - 1;
                const Size yCells = ny - 1;
                std::vector<BicubicCell> cells(xCells * yCells);

                // Solve 1D natural cubic splines along x for each row (fixed y_r).
                std::vector<Real> ax(ny * nx), bx(ny * xCells), cx(ny * xCells);
                for (Size r = 0; r < ny; ++r) {
                    const Size aRowOff = r * nx;
                    const Size bcRowOff = r * xCells;
                    xFactor.solveCoefficients(this->zData_.row_begin(r),
                                              ax.begin() + aRowOff,
                                              bx.begin() + bcRowOff,
                                              cx.begin() + bcRowOff);
                }

                // By linearity of natural cubic splines, apply the y-direction
                // spline operator to each of the four x-monomial coefficient slices
                // (1, u, u^2, u^3) to obtain exact O(1) bicubic tensor cells.
                std::vector<Real> c0(ny), c1(ny), c2(ny), c3(ny);
                std::vector<Real> a0(ny), a1(ny), a2(ny), a3(ny);
                std::vector<Real> b0(yCells), b1(yCells), b2(yCells), b3(yCells);
                std::vector<Real> d0(yCells), d1(yCells), d2(yCells), d3(yCells);

                for (Size i = 0; i < xCells; ++i) {
                    const Size cellColOff = i * yCells;
                    for (Size r = 0; r < yCells; ++r) {
                        const Size aOff = r * nx + i;
                        const Size bcOff = r * xCells + i;
                        const Real v0 = this->zData_[r][i];
                        const Real v1 = ax[aOff];
                        const Real v2 = bx[bcOff];
                        const Real v3 = cx[bcOff];
                        c0[r] = v0;
                        c1[r] = v1;
                        c2[r] = v2;
                        c3[r] = v3;
                        BicubicCell& cell = cells[cellColOff + r];
                        cell.coeff[0][0] = v0;
                        cell.coeff[1][0] = v1;
                        cell.coeff[2][0] = v2;
                        cell.coeff[3][0] = v3;
                    }
                    {
                        const Size r = yCells;
                        c0[r] = this->zData_[r][i];
                        c1[r] = ax[r * nx + i];
                        c2[r] = bx[r * xCells + i];
                        c3[r] = cx[r * xCells + i];
                    }

                    yFactor.solveCoefficients4(c0.begin(), c1.begin(), c2.begin(), c3.begin(),
                                               a0.begin(), a1.begin(), a2.begin(), a3.begin(),
                                               b0.begin(), b1.begin(), b2.begin(), b3.begin(),
                                               d0.begin(), d1.begin(), d2.begin(), d3.begin());
                    for (Size j = 0; j < yCells; ++j) {
                        BicubicCell& cell = cells[cellColOff + j];
                        cell.coeff[0][1] = a0[j];
                        cell.coeff[0][2] = b0[j];
                        cell.coeff[0][3] = d0[j];
                        cell.coeff[1][1] = a1[j];
                        cell.coeff[1][2] = b1[j];
                        cell.coeff[1][3] = d1[j];
                        cell.coeff[2][1] = a2[j];
                        cell.coeff[2][2] = b2[j];
                        cell.coeff[2][3] = d2[j];
                        cell.coeff[3][1] = a3[j];
                        cell.coeff[3][2] = b3[j];
                        cell.coeff[3][3] = d3[j];
                    }
                }
                cells_.swap(cells);
                ny_ = ny;
            }
            Real value(Real x, Real y) const override {
                const Size ix = this->locateX(x);
                const Size iy = this->locateY(y);
                const Real dx = x - this->xBegin_[ix];
                const Real dy = y - this->yBegin_[iy];
                const BicubicCell& cell = cells_[ix * (ny_ - 1) + iy];

                const Real p0 = cell.coeff[0][0]
                    + dy * (cell.coeff[0][1] + dy * (cell.coeff[0][2] + dy * cell.coeff[0][3]));
                const Real p1 = cell.coeff[1][0]
                    + dy * (cell.coeff[1][1] + dy * (cell.coeff[1][2] + dy * cell.coeff[1][3]));
                const Real p2 = cell.coeff[2][0]
                    + dy * (cell.coeff[2][1] + dy * (cell.coeff[2][2] + dy * cell.coeff[2][3]));
                const Real p3 = cell.coeff[3][0]
                    + dy * (cell.coeff[3][1] + dy * (cell.coeff[3][2] + dy * cell.coeff[3][3]));
                return p0 + dx * (p1 + dx * (p2 + dx * p3));
            }

            Real derivativeX(Real x, Real y) const override {
                const Size ix = this->locateX(x);
                const Size iy = this->locateY(y);
                const Real dx = x - this->xBegin_[ix];
                const Real dy = y - this->yBegin_[iy];
                const BicubicCell& cell = cells_[ix * (ny_ - 1) + iy];

                const Real p1 = cell.coeff[1][0]
                    + dy * (cell.coeff[1][1] + dy * (cell.coeff[1][2] + dy * cell.coeff[1][3]));
                const Real p2 = cell.coeff[2][0]
                    + dy * (cell.coeff[2][1] + dy * (cell.coeff[2][2] + dy * cell.coeff[2][3]));
                const Real p3 = cell.coeff[3][0]
                    + dy * (cell.coeff[3][1] + dy * (cell.coeff[3][2] + dy * cell.coeff[3][3]));
                return p1 + dx * (2.0 * p2 + 3.0 * dx * p3);
            }

            Real secondDerivativeX(Real x, Real y) const override {
                const Size ix = this->locateX(x);
                const Size iy = this->locateY(y);
                const Real dx = x - this->xBegin_[ix];
                const Real dy = y - this->yBegin_[iy];
                const BicubicCell& cell = cells_[ix * (ny_ - 1) + iy];

                const Real p2 = cell.coeff[2][0]
                    + dy * (cell.coeff[2][1] + dy * (cell.coeff[2][2] + dy * cell.coeff[2][3]));
                const Real p3 = cell.coeff[3][0]
                    + dy * (cell.coeff[3][1] + dy * (cell.coeff[3][2] + dy * cell.coeff[3][3]));
                return 2.0 * p2 + 6.0 * dx * p3;
            }

            Real derivativeY(Real x, Real y) const override {
                const Size ix = this->locateX(x);
                const Size iy = this->locateY(y);
                const Real dx = x - this->xBegin_[ix];
                const Real dy = y - this->yBegin_[iy];
                const BicubicCell& cell = cells_[ix * (ny_ - 1) + iy];

                const Real p0 = cell.coeff[0][1]
                    + dy * (2.0 * cell.coeff[0][2] + 3.0 * dy * cell.coeff[0][3]);
                const Real p1 = cell.coeff[1][1]
                    + dy * (2.0 * cell.coeff[1][2] + 3.0 * dy * cell.coeff[1][3]);
                const Real p2 = cell.coeff[2][1]
                    + dy * (2.0 * cell.coeff[2][2] + 3.0 * dy * cell.coeff[2][3]);
                const Real p3 = cell.coeff[3][1]
                    + dy * (2.0 * cell.coeff[3][2] + 3.0 * dy * cell.coeff[3][3]);
                return p0 + dx * (p1 + dx * (p2 + dx * p3));
            }

            Real secondDerivativeY(Real x, Real y) const override {
                const Size ix = this->locateX(x);
                const Size iy = this->locateY(y);
                const Real dx = x - this->xBegin_[ix];
                const Real dy = y - this->yBegin_[iy];
                const BicubicCell& cell = cells_[ix * (ny_ - 1) + iy];

                const Real p0 = 2.0 * cell.coeff[0][2] + 6.0 * dy * cell.coeff[0][3];
                const Real p1 = 2.0 * cell.coeff[1][2] + 6.0 * dy * cell.coeff[1][3];
                const Real p2 = 2.0 * cell.coeff[2][2] + 6.0 * dy * cell.coeff[2][3];
                const Real p3 = 2.0 * cell.coeff[3][2] + 6.0 * dy * cell.coeff[3][3];
                return p0 + dx * (p1 + dx * (p2 + dx * p3));
            }

            Real derivativeXY(Real x, Real y) const override {
                const Size ix = this->locateX(x);
                const Size iy = this->locateY(y);
                const Real dx = x - this->xBegin_[ix];
                const Real dy = y - this->yBegin_[iy];
                const BicubicCell& cell = cells_[ix * (ny_ - 1) + iy];

                const Real p1 = cell.coeff[1][1]
                    + dy * (2.0 * cell.coeff[1][2] + 3.0 * dy * cell.coeff[1][3]);
                const Real p2 = cell.coeff[2][1]
                    + dy * (2.0 * cell.coeff[2][2] + 3.0 * dy * cell.coeff[2][3]);
                const Real p3 = cell.coeff[3][1]
                    + dy * (2.0 * cell.coeff[3][2] + 3.0 * dy * cell.coeff[3][3]);
                return p1 + dx * (2.0 * p2 + 3.0 * dx * p3);
            }

          private:
            Size ny_ = 0;
            std::vector<BicubicCell> cells_;
        };

    }

    //! bicubic-spline interpolation between discrete points
    /*! \ingroup interpolations
        \todo revise end conditions
        \warning See the Interpolation class for information about the
                 required lifetime of the underlying data.
    */
    class BicubicSpline : public Interpolation2D {
      public:
        /*! \pre the \f$ x \f$ and \f$ y \f$ values must be sorted. */
        template <class I1, class I2, class M>
        BicubicSpline(const I1& xBegin, const I1& xEnd,
                      const I2& yBegin, const I2& yEnd,
                      const M& zData) {
            impl_ = ext::shared_ptr<Interpolation2D::Impl>(
                  new detail::BicubicSplineImpl<I1,I2,M>(xBegin, xEnd,
                                                         yBegin, yEnd, zData));
        }
        
        Real derivativeX(Real x, Real y) const {
            checkRange(x, y, false);
            return ext::dynamic_pointer_cast<detail::BicubicSplineDerivatives>
                    (impl_)->derivativeX(x, y);
        }
        Real derivativeY(Real x, Real y) const {
            checkRange(x, y, false);
            return ext::dynamic_pointer_cast<detail::BicubicSplineDerivatives>
                    (impl_)->derivativeY(x, y);
        }
        Real secondDerivativeX(Real x, Real y) const {
            checkRange(x, y, false);
            return ext::dynamic_pointer_cast<detail::BicubicSplineDerivatives>
                    (impl_)->secondDerivativeX(x, y);
        }
        Real secondDerivativeY(Real x, Real y) const {
            checkRange(x, y, false);
            return ext::dynamic_pointer_cast<detail::BicubicSplineDerivatives>
                    (impl_)->secondDerivativeY(x, y);
        }
        
        Real derivativeXY(Real x, Real y) const {
            checkRange(x, y, false);
            return ext::dynamic_pointer_cast<detail::BicubicSplineDerivatives>
                    (impl_)->derivativeXY(x, y);            
        }
    };

    //! bicubic-spline-interpolation factory
    class Bicubic {
      public:
        template <class I1, class I2, class M>
        Interpolation2D interpolate(const I1& xBegin, const I1& xEnd,
                                    const I2& yBegin, const I2& yEnd,
                                    const M& z) const {
            return BicubicSpline(xBegin,xEnd,yBegin,yEnd,z);
        }
    };

}

#endif
